@echo off
rem Regenerates config/ and sources.cmake for the FFmpeg submodule (see CMakeLists.txt here).
rem Needs: VS 2022 Build Tools, LLVM (clang-cl, lld-link, llvm-lib), Git for Windows (bash), Python.
rem Run from anywhere; configure writes into build\ffcfg.
setlocal
set HERE=%~dp0
set ROOT=%HERE%..\..\..
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set PATH=C:\Program Files\LLVM\bin;%PATH%
if not exist "%ROOT%\build\ffcfg" mkdir "%ROOT%\build\ffcfg"
pushd "%ROOT%\build\ffcfg"
"C:\Program Files\Git\usr\bin\bash.exe" -c "export PATH=/usr/bin:$PATH; ../../runtime/thirdparty/FFmpeg/configure --toolchain=msvc --cc=clang-cl --cxx=clang-cl --ld=lld-link --ar=llvm-lib --target-os=win64 --arch=x86_64 --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect --disable-avdevice --disable-avformat --disable-swscale --disable-swresample --disable-avfilter --disable-x86asm --disable-inline-asm --disable-debug --enable-decoder=xma1,xma2,wmapro,wmav2,wmv3 --enable-static --disable-shared" > configure.log 2>&1 || (echo configure failed, see build\ffcfg\configure.log & popd & exit /b 1)
copy /y config.h "%HERE%config\" >nul
copy /y config_components.h "%HERE%config\" >nul
copy /y libavutil\avconfig.h "%HERE%config\libavutil\" >nul
copy /y libavcodec\codec_list.c "%HERE%config\libavcodec\" >nul
copy /y libavcodec\parser_list.c "%HERE%config\libavcodec\" >nul
copy /y libavcodec\bsf_list.c "%HERE%config\libavcodec\" >nul
popd
py -I "%HERE%gen_sources.py" "%ROOT%\runtime\thirdparty\FFmpeg" "%ROOT%\build\ffcfg" "%HERE%sources.cmake"
rem config\libavutil\ffversion.h is hand-written: update FFMPEG_VERSION to the new tag.
