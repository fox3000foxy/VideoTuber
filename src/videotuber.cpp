// SPDX-License-Identifier: GPL-2.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <obs-module.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libswscale/swscale.h>
}
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <sstream>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

OBS_DECLARE_MODULE()
OBS_MODULE_AUTHOR("VideoTuber")
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;
struct Image { int w=0,h=0; double t=0; std::vector<uint8_t> pixels; };
struct Pair {
    Image original;
    std::vector<uint8_t> closed;
    int x0=0,y0=0,x1=0,y1=0;
};
struct Config {
    std::string original, patch, client, channel, user;
    int x=0,y=0,w=100,h=100, mode=0;
    bool debug_region=false;
    double feather=.35;
    int open_ms=150,close_ms=200,hold_ms=100;
};
struct Reader {
    AVFormatContext *fmt=nullptr; AVCodecContext *codec=nullptr;
    AVPacket *pkt=nullptr; AVFrame *frame=nullptr; SwsContext *sws=nullptr;
    std::vector<uint8_t> conversion_buffer;
    int stream=-1; bool drained=false; double step=1./60., origin=0, last=-1; bool first=true;
    ~Reader(){if(sws)sws_freeContext(sws); av_frame_free(&frame);av_packet_free(&pkt);avcodec_free_context(&codec);avformat_close_input(&fmt);}
    bool open(const std::string &path){
        if(avformat_open_input(&fmt,path.c_str(),nullptr,nullptr)<0 || avformat_find_stream_info(fmt,nullptr)<0)return false;
        const AVCodec *dec=nullptr;
        stream=av_find_best_stream(fmt,AVMEDIA_TYPE_VIDEO,-1,-1,&dec,0);
        if(stream<0 || !dec)return false;
        codec=avcodec_alloc_context3(dec);
        if(!codec || avcodec_parameters_to_context(codec,fmt->streams[stream]->codecpar)<0)return false;
        codec->thread_count=2;
        if(avcodec_open2(codec,dec,nullptr)<0)return false;
        AVRational fps=av_guess_frame_rate(fmt,fmt->streams[stream],nullptr);
        if(fps.num>0&&fps.den>0)step=av_q2d(av_inv_q(fps));
        pkt=av_packet_alloc();frame=av_frame_alloc();
        return pkt&&frame;
    }
    bool next(Image &out){
        for(;;){
            int r=avcodec_receive_frame(codec,frame);
            if(r==0)break;
            if(r==AVERROR_EOF||r!=AVERROR(EAGAIN)||drained)return false;
            for(;;){
                if(av_read_frame(fmt,pkt)<0){avcodec_send_packet(codec,nullptr);drained=true;break;}
                if(pkt->stream_index!=stream){av_packet_unref(pkt);continue;}
                r=avcodec_send_packet(codec,pkt);av_packet_unref(pkt);
                if(r<0&&r!=AVERROR(EAGAIN))continue;
                break;
            }
        }
        int w=frame->width,h=frame->height;
        if(w<=0||h<=0||w>8192||h>8192)return false;
        sws=sws_getCachedContext(sws,w,h,(AVPixelFormat)frame->format,w,h,AV_PIX_FMT_BGRA,SWS_BILINEAR,nullptr,nullptr,nullptr);
        if(!sws)return false;
        out.w=w;out.h=h;out.pixels.resize(size_t(w)*h*4);
        // libswscale SIMD paths may access padding beyond the visible row.
        // Decode into an aligned, padded buffer, then pack the visible pixels.
        constexpr size_t alignment=64;
        const size_t row_bytes=size_t(w)*4;
        const size_t pitch=(row_bytes+alignment-1)&~(alignment-1);
        conversion_buffer.resize(pitch*h+alignment+AV_INPUT_BUFFER_PADDING_SIZE);
        auto address=reinterpret_cast<uintptr_t>(conversion_buffer.data());
        auto *aligned=reinterpret_cast<uint8_t*>((address+alignment-1)&~(uintptr_t(alignment)-1));
        uint8_t *dst[]={aligned};int stride[]={static_cast<int>(pitch)};
        if(sws_scale(sws,frame->data,frame->linesize,0,h,dst,stride)!=h)return false;
        for(int y=0;y<h;++y)
            std::memcpy(out.pixels.data()+size_t(y)*row_bytes,aligned+size_t(y)*pitch,row_bytes);
        double pts=frame->best_effort_timestamp==AV_NOPTS_VALUE ? (first?0:origin+last+step) :
            frame->best_effort_timestamp*av_q2d(fmt->streams[stream]->time_base);
        if(first){origin=pts;first=false;}
        out.t=std::max(0.,pts-origin);
        if(last>=0&&out.t<=last)out.t=last+step;
        last=out.t;return true;
    }
    bool rewind(){
        if(av_seek_frame(fmt,stream,0,AVSEEK_FLAG_BACKWARD)<0)return false;
        avcodec_flush_buffers(codec);drained=false;first=true;last=-1;return true;
    }
};

struct VT {
    obs_source_t *context; bool filter;
    std::mutex config_lock,frame_lock;
    Config cfg;
    std::shared_ptr<Pair> latest,displayed;
    std::atomic<bool> stop_video{false},stop_ipc{false},speaking{false},connected{false};
    // Even before the first decoded frame, OBS filters need nonzero dimensions.
    std::atomic<int> width{640},height{360},mode{0};
    std::atomic<bool> frame_ready{false};
    std::atomic<int64_t> last_render_ms{0};
    std::atomic<bool> detect_busy{false};
    std::atomic<int> open_ms{150},close_ms{200},hold_ms{100};
    // These values are accessed only from the OBS rendering thread.
    double transition=0.;
    bool transition_initialized=false;
    int64_t last_transition_ms=0,last_spoke_ms=-1000000;
    int last_alpha=-1;
    bool last_debug=false;
    int last_debug_bounds[4]={};
    std::vector<uint8_t> debug_pixels;
    std::vector<uint8_t> transition_pixels;
    std::thread video,ipc;
    gs_texture_t *texture=nullptr,*placeholder=nullptr;
    int texw=0,texh=0;
    VT(obs_source_t *s,bool f):context(s),filter(f){}
    Config config(){std::lock_guard<std::mutex> l(config_lock);return cfg;}
};

static void blend(Pair &pair,const Image &p,const Config &c){
    const auto &o=pair.original;
    pair.closed=o.pixels;
    if(c.w<=0||c.h<=0||p.w<=0||p.h<=0||p.pixels.empty())return;
    bool full=p.w==o.w&&p.h==o.h;
    int x0=std::max(0,c.x),y0=std::max(0,c.y);
    int x1=std::min(o.w,c.x+c.w),y1=std::min(o.h,c.y+c.h);
    pair.x0=x0;pair.y0=y0;pair.x1=x1;pair.y1=y1;
    const double feather=std::clamp(c.feather,0.01,1.0);
    for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){
        double u=(x+.5-c.x)/c.w,v=(y+.5-c.y)/c.h;
        double r=std::hypot(2*u-1,2*v-1);
        double a=std::clamp((1.-r)/feather,0.,1.);a=a*a*(3.-2.*a);
        if(a<=0)continue;
        int px=full?x:std::clamp(int(u*p.w),0,p.w-1);
        int py=full?y:std::clamp(int(v*p.h),0,p.h-1);
        auto dst=&pair.closed[(size_t(y)*o.w+x)*4];
        auto src=&p.pixels[(size_t(py)*p.w+px)*4];
        for(int k=0;k<3;++k)dst[k]=uint8_t(std::lround(dst[k]+a*(src[k]-dst[k])));
    }
}
static int64_t clock_ms(){return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();}
static bool wait_until(VT *v,Clock::time_point deadline){
    while(!v->stop_video && Clock::now()<deadline)
        std::this_thread::sleep_until(std::min(deadline,Clock::now()+5ms));
    return !v->stop_video;
}
static void video_thread(VT *v,Config c){
    Reader a,b;
    if(!a.open(c.original)){blog(LOG_WARNING,"[VideoTuber] Cannot open original video");return;}
    bool patched=!c.patch.empty()&&b.open(c.patch);
    if(!patched)blog(LOG_WARNING,"[VideoTuber] Cannot open patched video; showing original");
    while(!v->stop_video){
        auto start=Clock::now();
        Image next,prev; bool have_next=patched&&b.next(next);
        bool have_prev=false; double endtime=0; bool any=false;
        while(!v->stop_video){
            auto pair=std::make_shared<Pair>();
            if(!a.next(pair->original))break;
            if(!any)start=Clock::now();
            any=true; double t=pair->original.t;
            endtime=t+a.step;
            while(have_next&&next.t<=t+a.step*.20){
                prev=std::move(next);have_prev=true;have_next=b.next(next);
            }
            // Prefer a nearby frame at the same timestamp; never freeze a stale patch.
            const Image *p=have_prev?&prev:nullptr;
            if(have_next&&(!p||std::abs(next.t-t)<std::abs(p->t-t)))p=&next;
            if(p&&std::abs(p->t-t)<=std::max(a.step,b.step)*1.5)blend(*pair,*p,v->config());
            auto deadline=start+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(t));
            if(!wait_until(v,deadline))return;
            // Keep the original media clock even if decoding is briefly late.
            if(Clock::now()-deadline>250ms)continue;
            v->width=pair->original.w;v->height=pair->original.h;
            {std::lock_guard<std::mutex> l(v->frame_lock);v->latest=std::move(pair);v->frame_ready=true;}
            // Pause both decoders on the same clock when no OBS render consumes frames.
            if(clock_ms()-v->last_render_ms.load()>2000){
                auto paused=Clock::now();
                while(!v->stop_video && clock_ms()-v->last_render_ms.load()>2000)std::this_thread::sleep_for(50ms);
                start+=Clock::now()-paused;
            }
        }
        if(!any||!wait_until(v,start+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(endtime)))||!a.rewind())return;
        if(patched&&!b.rewind())patched=false;
    }
}

static bool digits(const std::string &s){return !s.empty()&&std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';});}
static bool write_all(HANDLE h,const void *p,DWORD n){
    auto b=static_cast<const uint8_t*>(p);while(n){DWORD k=0;if(!WriteFile(h,b,n,&k,nullptr)||!k)return false;b+=k;n-=k;}return true;
}
static bool send_packet(HANDLE h,uint32_t op,const std::string &s){
    uint32_t header[2]={op,(uint32_t)s.size()};
    return write_all(h,header,8)&&write_all(h,s.data(),header[1]);
}
static bool read_all(VT *v,HANDLE h,void *p,DWORD n){
    auto b=static_cast<uint8_t*>(p);
    while(n&&!v->stop_ipc){
        DWORD avail=0,got=0;
        if(!PeekNamedPipe(h,nullptr,0,nullptr,&avail,nullptr))return false;
        if(!avail){std::this_thread::sleep_for(10ms);continue;}
        if(!ReadFile(h,b,std::min(n,avail),&got,nullptr)||!got)return false;
        n-=got;b+=got;
    }return n==0;
}
static bool receive_packet(VT *v,HANDLE h,uint32_t &op,std::string &s){
    uint32_t header[2];
    if(!read_all(v,h,header,8)||header[1]>1024*1024)return false;
    op=header[0];s.resize(header[1]);return read_all(v,h,s.data(),header[1]);
}
static bool ipc_session(VT *v,HANDLE h,const Config &c){
    if(!send_packet(h,0,"{\"v\":1,\"client_id\":\""+c.client+"\"}"))return false;
    bool subscribed=false;
    while(!v->stop_ipc){
        uint32_t op;std::string json;
        if(!receive_packet(v,h,op,json)||op==2)return false;
        if(op==3){if(!send_packet(h,4,json))return false;continue;}
        if(op!=1)continue;
        obs_data_t *d=obs_data_create_from_json(json.c_str());if(!d)continue;
        std::string evt=obs_data_get_string(d,"evt");
        std::string cmd=obs_data_get_string(d,"cmd");
        if(evt=="READY"&&!subscribed){
            subscribed=true;
            for(const char *event:{"SPEAKING_START","SPEAKING_STOP"}){
                std::string e=event;
                if(!send_packet(h,1,"{\"cmd\":\"SUBSCRIBE\",\"evt\":\""+e+"\",\"args\":{\"channel_id\":\""+c.channel+"\"},\"nonce\":\""+e+"\"}")){obs_data_release(d);return false;}
            }
        }
        if(cmd=="SUBSCRIBE"&&!v->connected.exchange(true)){blog(LOG_INFO,"[VideoTuber] Discord IPC subscribed");}
        if(cmd=="DISPATCH"&&(evt=="SPEAKING_START"||evt=="SPEAKING_STOP")){
            obs_data_t *data=obs_data_get_obj(d,"data");
            if(data){
                if(c.user==obs_data_get_string(data,"user_id")&&c.channel==obs_data_get_string(data,"channel_id")){
                    v->speaking=(evt=="SPEAKING_START");
                }
                obs_data_release(data);
            }
        }
        obs_data_release(d);
    }return true;
}
static void ipc_thread(VT *v,Config c){
    if(!digits(c.client)||!digits(c.channel)||!digits(c.user))return;
    while(!v->stop_ipc){
        for(int i=0;i<10&&!v->stop_ipc;++i){
            std::wstring name=L"\\\\.\\pipe\\discord-ipc-"+std::to_wstring(i);
            HANDLE h=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
            if(h==INVALID_HANDLE_VALUE)continue;
            ipc_session(v,h,c);CloseHandle(h);
            v->speaking=false;v->connected=false;
        }
        for(int i=0;i<20&&!v->stop_ipc;++i)std::this_thread::sleep_for(100ms);
    }
}
static void stop_video(VT *v){v->stop_video=true;if(v->video.joinable())v->video.join();}
static void stop_ipc(VT *v){v->stop_ipc=true;if(v->ipc.joinable())v->ipc.join();v->speaking=false;v->connected=false;}
static void update(void *ptr,obs_data_t *s){
    auto *v=static_cast<VT*>(ptr);Config n;
    n.original=obs_data_get_string(s,"original");n.patch=obs_data_get_string(s,"patched");
    n.client=obs_data_get_string(s,"client_id");n.channel=obs_data_get_string(s,"channel_id");n.user=obs_data_get_string(s,"user_id");
    n.x=(int)obs_data_get_int(s,"x");n.y=(int)obs_data_get_int(s,"y");n.w=(int)obs_data_get_int(s,"width");n.h=(int)obs_data_get_int(s,"height");
    n.debug_region=obs_data_get_bool(s,"debug_region");
    n.feather=obs_data_get_double(s,"feather");n.mode=(int)obs_data_get_int(s,"mode");
    n.open_ms=std::clamp((int)obs_data_get_int(s,"open_ms"),0,500);
    n.close_ms=std::clamp((int)obs_data_get_int(s,"close_ms"),0,500);
    n.hold_ms=std::clamp((int)obs_data_get_int(s,"hold_ms"),0,1000);
    auto old=v->config();v->mode=n.mode;
    v->open_ms=n.open_ms;v->close_ms=n.close_ms;v->hold_ms=n.hold_ms;
    bool video_changed=n.original!=old.original||n.patch!=old.patch;
    bool ipc_changed=n.client!=old.client||n.channel!=old.channel||n.user!=old.user;
    if(video_changed)stop_video(v);
    if(ipc_changed)stop_ipc(v);
    {std::lock_guard<std::mutex> l(v->config_lock);v->cfg=n;}
    if(video_changed){
        {std::lock_guard<std::mutex> l(v->frame_lock);v->latest.reset();v->frame_ready=false;}
        // Preserve the last known dimensions while opening a new file.
        v->stop_video=false;
        if(!n.original.empty()){
            try{
                v->video=std::thread([v,n]{
                    try{video_thread(v,n);}
                    catch(...){blog(LOG_ERROR,"[VideoTuber] Video worker failed; keeping a safe output");}
                });
            }catch(...){blog(LOG_ERROR,"[VideoTuber] Could not start video worker");}
        }
    }
    if(ipc_changed){v->stop_ipc=false;v->ipc=std::thread(ipc_thread,v,n);}
}
static void defaults(obs_data_t *s){
    obs_data_set_default_bool(s,"debug_region",false);
    obs_data_set_default_int(s,"detect_samples",15);
    obs_data_set_default_int(s,"detect_margin",15);
    obs_data_set_default_int(s,"x",0);obs_data_set_default_int(s,"y",0);
    obs_data_set_default_int(s,"width",100);obs_data_set_default_int(s,"height",100);
    obs_data_set_default_double(s,"feather",.35);
    obs_data_set_default_int(s,"open_ms",150);
    obs_data_set_default_int(s,"close_ms",200);
    obs_data_set_default_int(s,"hold_ms",100);
    obs_data_set_default_string(s,"client_id","207646673902501888");
    obs_data_set_default_string(s,"channel_id","");
    obs_data_set_default_string(s,"user_id","");
}

// Optional, independently packaged MediaPipe detector. Never loads AI into OBS.
// The subprocess runs on a worker; only the OBS UI task changes the settings.
static std::wstring detector_path(){
    HMODULE module=nullptr;
    auto address=reinterpret_cast<LPCWSTR>(&detector_path);
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,address,&module))return {};
    wchar_t file[32768]={};
    DWORD len=GetModuleFileNameW(module,file,32768);
    if(!len||len>=32768)return {};
    std::wstring path(file,len);
    auto slash=path.find_last_of(L"\\/");
    if(slash==std::wstring::npos)return {};
    return path.substr(0,slash+1)+L"videotuber-detect.exe";
}
static std::wstring utf16(const std::string &text){
    if(text.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.c_str(),(int)text.size(),nullptr,0);
    if(n<=0)return {};
    std::wstring w(n,L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.c_str(),(int)text.size(),w.data(),n))return {};
    return w;
}
static bool launch_detector(const std::wstring &exe,const std::wstring &video,int samples,int margin,int output[4]){
    if(GetFileAttributesW(exe.c_str())==INVALID_FILE_ATTRIBUTES)return false;
    SECURITY_ATTRIBUTES security={sizeof(security),nullptr,TRUE};
    HANDLE read=nullptr,write=nullptr;
    if(!CreatePipe(&read,&write,&security,0))return false;
    SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOW si={};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdOutput=write;si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process={};
    std::wstring cmd=L"\""+exe+L"\" \""+video+L"\" --samples "+
        std::to_wstring(samples)+L" --margin "+std::to_wstring(margin)+L" --plain";
    BOOL ok=CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,
        CREATE_NO_WINDOW,nullptr,nullptr,&si,&process);
    CloseHandle(write);
    if(!ok){CloseHandle(read);return false;}
    // Do not wait indefinitely on a broken media decoder or detector.
    DWORD wait=WaitForSingleObject(process.hProcess,120000);
    if(wait==WAIT_TIMEOUT){
        TerminateProcess(process.hProcess,1);
        WaitForSingleObject(process.hProcess,5000);
    }
    DWORD code=1;GetExitCodeProcess(process.hProcess,&code);
    CloseHandle(process.hThread);CloseHandle(process.hProcess);
    char buffer[256]={};DWORD received=0;
    BOOL got=ReadFile(read,buffer,sizeof(buffer)-1,&received,nullptr);
    CloseHandle(read);
    if(wait!=WAIT_OBJECT_0||code!=0||!got||received==0)return false;
    int x,y,w,h;std::string extra;
    std::istringstream stream(std::string(buffer,received));
    if(!(stream>>x>>y>>w>>h)||(stream>>extra))return false;
    if(x<0||y<0||w<1||h<1||x>8192||y>8192||w>8192||h>8192)return false;
    output[0]=x;output[1]=y;output[2]=w;output[3]=h;
    return true;
}
struct DetectionResult {
    VT *instance;
    obs_source_t *source;
    std::string original;
    int bounds[4]={};
    int previous[4]={};
    bool success=false;
};
static void detection_ui(void *param){
    std::unique_ptr<DetectionResult> r(static_cast<DetectionResult*>(param));
    obs_data_t *settings=obs_source_get_settings(r->source);
    bool same=settings&&r->original==obs_data_get_string(settings,"original");
    if(same){
        const char *names[]={"x","y","width","height"};
        for(int i=0;i<4;++i)
            if((int)obs_data_get_int(settings,names[i])!=r->previous[i])same=false;
    }
    if(r->success&&same){
        obs_data_set_int(settings,"x",r->bounds[0]);obs_data_set_int(settings,"y",r->bounds[1]);
        obs_data_set_int(settings,"width",r->bounds[2]);obs_data_set_int(settings,"height",r->bounds[3]);
        obs_source_update(r->source,settings);
        blog(LOG_INFO,"[VideoTuber] Detected bounds x=%d y=%d width=%d height=%d",
            r->bounds[0],r->bounds[1],r->bounds[2],r->bounds[3]);
        std::wstring msg=L"Detected: X="+std::to_wstring(r->bounds[0])+
            L", Y="+std::to_wstring(r->bounds[1])+
            L", Width="+std::to_wstring(r->bounds[2])+
            L", Height="+std::to_wstring(r->bounds[3])+
            L".\n\nSettings saved. Reopen this properties panel to see the new numbers.";
        MessageBoxW(nullptr,msg.c_str(),L"VideoTuber - Mouth detected",MB_OK|MB_ICONINFORMATION|MB_SETFOREGROUND);
    }else{
        blog(LOG_WARNING,"[VideoTuber] Detection unsuccessful or original video changed");
        MessageBoxW(nullptr,
            same?L"Face detection failed. The previous bounds were preserved.\nCheck the OBS log, input video, and optional detector installation.":
                 L"The video or rectangle changed during detection. The result was discarded.",
            L"VideoTuber - Detection",MB_OK|MB_ICONWARNING|MB_SETFOREGROUND);
    }
    if(settings)obs_data_release(settings);
    r->instance->detect_busy=false;
    obs_source_release(r->source);
}
static bool detect_clicked(obs_properties_t *,obs_property_t *,void *data){
    VT *v=static_cast<VT*>(data);
    if(!v||v->detect_busy.exchange(true))return false;
    obs_data_t *settings=obs_source_get_settings(v->context);
    if(!settings){v->detect_busy=false;return false;}
    std::string original=obs_data_get_string(settings,"original");
    int samples=(int)obs_data_get_int(settings,"detect_samples");
    int margin=(int)obs_data_get_int(settings,"detect_margin");
    int previous[4]={(int)obs_data_get_int(settings,"x"),(int)obs_data_get_int(settings,"y"),
        (int)obs_data_get_int(settings,"width"),(int)obs_data_get_int(settings,"height")};
    obs_data_release(settings);
    if(samples<1||samples>120)samples=15;
    if(margin<0||margin>300)margin=15;
    auto exe=detector_path();
    if(original.empty()||exe.empty()||GetFileAttributesW(exe.c_str())==INVALID_FILE_ATTRIBUTES){
        v->detect_busy=false;
        MessageBoxW(nullptr,
            L"Choose and apply an original video first, and install videotuber-detect.exe next to videotuber.dll.",
            L"VideoTuber - Detector missing",MB_OK|MB_ICONWARNING|MB_SETFOREGROUND);
        return false;
    }
    auto ref=obs_source_get_ref(v->context);
    if(!ref){v->detect_busy=false;return false;}
    auto input=utf16(original);
    if(input.empty()){obs_source_release(ref);v->detect_busy=false;return false;}
    try{
        std::thread([v,ref,original,exe,input,samples,margin,previous]{
            auto *result=new DetectionResult{};
            result->instance=v;result->source=ref;result->original=original;
            std::copy(previous,previous+4,result->previous);
            result->success=launch_detector(exe,input,samples,margin,result->bounds);
            obs_queue_task(OBS_TASK_UI,detection_ui,result,false);
        }).detach();
    }catch(...){
        obs_source_release(ref);v->detect_busy=false;
        blog(LOG_ERROR,"[VideoTuber] Could not start detector worker");
        return false;
    }
    blog(LOG_INFO,"[VideoTuber] Mouth detection started (%d samples, %dpx margin)",samples,margin);
    return false;
}
static obs_properties_t *properties(void *data){
    auto *p=obs_properties_create();
    obs_properties_add_path(p,"original","Original video",OBS_PATH_FILE,"Videos (*.mp4 *.mkv *.mov *.webm);;All files (*.*)",nullptr);
    obs_properties_add_path(p,"patched","Patched video",OBS_PATH_FILE,"Videos (*.mp4 *.mkv *.mov *.webm);;All files (*.*)",nullptr);
    obs_properties_add_int(p,"detect_samples","Detection samples",1,120,1);
    obs_properties_add_int(p,"detect_margin","Detection padding (px)",0,300,1);
    obs_properties_add_button2(p,"detect_button","Detect mouth bounds (offline)",detect_clicked,data);
    obs_properties_add_int(p,"x","X (px)",0,8192,1);obs_properties_add_int(p,"y","Y (px)",0,8192,1);
    obs_properties_add_int(p,"width","Width (px)",1,8192,1);obs_properties_add_int(p,"height","Height (px)",1,8192,1);
    obs_properties_add_bool(p,"debug_region","Show mouth region (debug)");
    obs_properties_add_float_slider(p,"feather","Edge feather",.01,1,.01);
    obs_properties_add_int_slider(p,"open_ms","Opening (ms)",0,500,1);
    obs_properties_add_int_slider(p,"close_ms","Closing (ms)",0,500,1);
    obs_properties_add_int_slider(p,"hold_ms","Hold before closing (ms)",0,1000,10);
    auto *m=obs_properties_add_list(p,"mode","Mode",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(m,"Discord IPC (automatic)",0);obs_property_list_add_int(m,"Closed mouth (test)",1);obs_property_list_add_int(m,"Original video (test)",2);
    obs_properties_add_text(p,"client_id","Discord application ID",OBS_TEXT_DEFAULT);
    obs_properties_add_text(p,"channel_id","Discord channel ID",OBS_TEXT_DEFAULT);
    obs_properties_add_text(p,"user_id","Discord user ID",OBS_TEXT_DEFAULT);
    return p;
}
static void *create_common(obs_data_t *s,obs_source_t *src,bool f){auto *v=new VT(src,f);update(v,s);return v;}
static void *create_filter(obs_data_t *s,obs_source_t *src){return create_common(s,src,true);}
static void *create_source(obs_data_t *s,obs_source_t *src){return create_common(s,src,false);}
static void destroy(void *ptr){
    auto *v=static_cast<VT*>(ptr);stop_video(v);stop_ipc(v);
    if(v->texture||v->placeholder){
        obs_enter_graphics();
        if(v->texture)gs_texture_destroy(v->texture);
        if(v->placeholder)gs_texture_destroy(v->placeholder);
        obs_leave_graphics();
    }delete v;
}
static uint32_t get_width(void *ptr){
    auto *v=static_cast<VT*>(ptr);
    auto *t=v->filter&&!v->frame_ready?obs_filter_get_target(v->context):nullptr;
    uint32_t w=t?obs_source_get_base_width(t):0;
    return w?w:static_cast<uint32_t>(v->width.load());
}
static uint32_t get_height(void *ptr){
    auto *v=static_cast<VT*>(ptr);
    auto *t=v->filter&&!v->frame_ready?obs_filter_get_target(v->context):nullptr;
    uint32_t h=t?obs_source_get_base_height(t):0;
    return h?h:static_cast<uint32_t>(v->height.load());
}
// Move toward the target using one shared visual clock, then smooth the
// opacity curve. Reversals continue from the current opacity.
static int transition_alpha(VT *v,int64_t now){
    int mode=v->mode.load();
    if(mode==0&&v->speaking.load())v->last_spoke_ms=now;
    bool closed=mode==1||(mode==0&&!v->speaking.load()&&now-v->last_spoke_ms>=v->hold_ms.load());
    double target=closed?1.:0.;
    int duration=closed?v->close_ms.load():v->open_ms.load();
    int64_t elapsed=std::max<int64_t>(0,now-v->last_transition_ms);
    if(!v->transition_initialized||elapsed>500||duration==0){
        v->transition=target;v->transition_initialized=true;
    }else{
        double step=double(elapsed)/duration;
        if(target>v->transition)v->transition=std::min(target,v->transition+step);
        else v->transition=std::max(target,v->transition-step);
    }
    v->last_transition_ms=now;
    double a=v->transition;
    return int(std::lround(256.*a*a*(3.-2.*a)));
}
static const uint8_t *transition_image(VT *v,const Pair &f,int a){
    if(a<=0||f.closed.empty())return f.original.pixels.data();
    if(a>=256)return f.closed.data();
    // Only the mouth ROI is interpolated; the rest of the original is untouched.
    v->transition_pixels=f.original.pixels;
    for(int y=f.y0;y<f.y1;++y)for(int x=f.x0;x<f.x1;++x){
        size_t k=(size_t(y)*f.original.w+x)*4;
        for(int c=0;c<3;++c){
            unsigned b=f.original.pixels[k+c],p=f.closed[k+c];
            v->transition_pixels[k+c]=uint8_t((b*(256-a)+p*a+128)/256);
        }
    }
    return v->transition_pixels.data();
}
// Draw the actual elliptical mask boundary and its bounding rectangle.
static const uint8_t *debug_image(VT *v,const uint8_t *pixels,int w,int h,const Config &c){
    v->debug_pixels.assign(pixels,pixels+size_t(w)*h*4);
    if(c.w<=0||c.h<=0)return v->debug_pixels.data();
    int x0=std::clamp(c.x,0,w),y0=std::clamp(c.y,0,h);
    int x1=std::clamp(c.x+c.w,0,w),y1=std::clamp(c.y+c.h,0,h);
    double rx=c.w*.5,ry=c.h*.5;
    for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){
        double r=std::hypot((x+.5-c.x-rx)/rx,(y+.5-c.y-ry)/ry);
        bool edge=x-c.x<2||c.x+c.w-1-x<2||y-c.y<2||c.y+c.h-1-y<2;
        if(!edge&&std::abs(r-1.)>2./std::min(rx,ry))continue;
        auto *p=&v->debug_pixels[(size_t(y)*w+x)*4];
        p[0]=0;p[1]=0;p[2]=255;p[3]=255;
    }
    return v->debug_pixels.data();
}
static void render_placeholder(VT *v){
    if(v->filter){
        auto *target=obs_filter_get_target(v->context);
        if(target&&obs_source_get_base_width(target)&&obs_source_get_base_height(target)){
            obs_source_skip_video_filter(v->context);
            return;
        }
    }
    // Draw a transparent pixel, scaled to the reported source size. This also
    // gives chained shader/scale filters a valid render target during reloads.
    if(!v->placeholder){
        const uint8_t transparent[4]={0,0,0,0};
        const uint8_t *data[]={transparent};
        v->placeholder=gs_texture_create(1,1,GS_BGRA,1,data,0);
    }
    auto *effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
    if(!v->placeholder||!effect)return;
    gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),v->placeholder);
    while(gs_effect_loop(effect,"Draw"))gs_draw_sprite(v->placeholder,0,get_width(v),get_height(v));
}
static void render(void *ptr,gs_effect_t *){
    auto *v=static_cast<VT*>(ptr);const auto now=clock_ms();v->last_render_ms=now;std::shared_ptr<Pair> f;
    {std::lock_guard<std::mutex> l(v->frame_lock);f=v->latest;}
    if(!f){render_placeholder(v);return;}
    int w=f->original.w,h=f->original.h;
    int alpha=transition_alpha(v,now);if(f->closed.empty())alpha=0;
    bool new_tex=!v->texture||w!=v->texw||h!=v->texh;
    if(new_tex){
        if(v->texture)gs_texture_destroy(v->texture);
        v->texture=gs_texture_create(w,h,GS_BGRA,1,nullptr,GS_DYNAMIC);
        v->texw=w;v->texh=h;
    }
    if(!v->texture){render_placeholder(v);return;}
    auto c=v->config();
    int bounds[]={c.x,c.y,c.w,c.h};
    bool debug_changed=c.debug_region!=v->last_debug||
        (c.debug_region&&!std::equal(bounds,bounds+4,v->last_debug_bounds));
    if(new_tex||v->displayed!=f||v->last_alpha!=alpha||debug_changed){
        auto pixels=transition_image(v,*f,alpha);
        if(c.debug_region)pixels=debug_image(v,pixels,w,h,c);
        gs_texture_set_image(v->texture,pixels,w*4,false);
        v->last_debug=c.debug_region;
        std::copy(bounds,bounds+4,v->last_debug_bounds);
        v->displayed=f;v->last_alpha=alpha;
    }
    gs_effect_t *effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
    if(!effect)return;
    gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),v->texture);
    while(gs_effect_loop(effect,"Draw"))gs_draw_sprite(v->texture,0,w,h);
}
static const char *name_filter(void *){return "VideoTuber - Synchronized mouth";}
static const char *name_source(void *){return "VideoTuber";}
static obs_source_info filter_info={},source_info={};
static void fill(obs_source_info &i,bool f){
    i.id=f?"videotuber_mouth_filter":"videotuber_video_source";
    i.type=f?OBS_SOURCE_TYPE_FILTER:OBS_SOURCE_TYPE_INPUT;
    i.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_CUSTOM_DRAW;
    i.get_name=f?name_filter:name_source;i.create=f?create_filter:create_source;
    i.destroy=destroy;i.update=update;i.get_defaults=defaults;i.get_properties=properties;
    i.get_width=get_width;i.get_height=get_height;i.video_render=render;
}
MODULE_EXPORT const char *obs_module_description(){return "Synchronized dual-video avatar and local Discord speaking detection";}
MODULE_EXPORT bool obs_module_load(){
    fill(filter_info,true);fill(source_info,false);
    obs_register_source(&filter_info);obs_register_source(&source_info);
    blog(LOG_INFO,"[VideoTuber] Native source and filter loaded");return true;
}
