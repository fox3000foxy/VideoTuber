# SPDX-License-Identifier: GPL-2.0-or-later
import argparse,json,math
import cv2,mediapipe as mp
from mediapipe.tasks.python import vision,BaseOptions
p=argparse.ArgumentParser()
p.add_argument('video'); p.add_argument('--model',required=True)
p.add_argument('--samples',type=int,default=15); p.add_argument('--margin',type=int,default=15)
a=p.parse_args()
assert a.samples>0 and a.margin>=0
cap=cv2.VideoCapture(a.video)
n=int(cap.get(cv2.CAP_PROP_FRAME_COUNT)); w=int(cap.get(3)); h=int(cap.get(4))
if min(n,w,h)<=0: raise RuntimeError('Cannot read video')
lip=[61,146,91,181,84,17,314,405,321,375,291,409,270,269,267,0,37,39,40,185]
points=[]; missed=[]
with vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(base_options=BaseOptions(model_asset_path=a.model),num_faces=1)) as det:
 for i in range(a.samples):
  frame=min(n-1,int((i+.5)*n/a.samples))
  cap.set(cv2.CAP_PROP_POS_FRAMES,frame)
  ok,f=cap.read()
  if not ok: missed.append(frame); continue
  r=det.detect(mp.Image(image_format=mp.ImageFormat.SRGB,data=cv2.cvtColor(f,cv2.COLOR_BGR2RGB)))
  if not r.face_landmarks: missed.append(frame); continue
  points.extend((r.face_landmarks[0][j].x*w,r.face_landmarks[0][j].y*h) for j in lip)
cap.release()
if not points: raise RuntimeError('No face detected')
x=max(0,math.floor(min(q[0] for q in points))-a.margin)
y=max(0,math.floor(min(q[1] for q in points))-a.margin)
right=min(w,math.ceil(max(q[0] for q in points))+a.margin)
bottom=min(h,math.ceil(max(q[1] for q in points))+a.margin)
print(json.dumps(dict(x=x,y=y,width=right-x,height=bottom-y,samples=a.samples,missed=missed),indent=2))
