# Third-party components

VideoTuber's native OBS plugin uses OBS Studio and FFmpeg libraries provided by the user's OBS installation. The optional mouth detector is a separately packaged Python executable and includes third-party components.

- MediaPipe, Google: https://github.com/google-ai-edge/mediapipe
- Face Landmarker model bundle, Google MediaPipe: https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/latest/face_landmarker.task
- OpenCV (including OpenCV contrib Python wheels): https://github.com/opencv/opencv
- PyInstaller: https://github.com/pyinstaller/pyinstaller
- Python: https://www.python.org/
- NumPy and transitive Python dependencies: see their respective distributions.

These components and model artifacts remain under their own respective licenses. VideoTuber is not affiliated with their maintainers.
