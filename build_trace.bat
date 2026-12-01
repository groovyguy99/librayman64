@echo off
call "%~dp0..\EarthwormJimRe3D\tools\vsenv.bat" cmake -S "%~dp0." -B "%~dp0build_trace" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRAY64_TRACE=ON -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
if errorlevel 1 exit /b 1
call "%~dp0..\EarthwormJimRe3D\tools\vsenv.bat" cmake --build "%~dp0build_trace"
