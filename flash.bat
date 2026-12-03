@echo off
rem Build + nap firmware cho Pico 2 W. Bam dup file nay la xong.
rem   flash.bat           -> nap BangTaiPhanLoai (firmware chinh)
rem   flash.bat servo     -> nap TestServoTram1 (hieu chinh servo tram 1)
rem   flash.bat servo2    -> nap TestTwoServos (thu lan luot hai servo)
rem   flash.bat tof       -> nap TestToF
rem   flash.bat relay     -> nap TestRelay
rem   flash.bat nobuild   -> chi nap lai UF2 da build
setlocal
cd /d "%~dp0"

set "SDK="
if exist "%~dp0build-dashboard\pico-toolchain\sdk\2.3.1\pico_sdk_init.cmake" set "SDK=%~dp0build-dashboard\pico-toolchain"
if not defined SDK if exist "%~dp0build-dashboard\pico-toolchain\cmake" set "SDK=%~dp0build-dashboard\pico-toolchain"
if not defined SDK set "SDK=%USERPROFILE%\.pico-sdk"

set "CMAKE=%SDK%\cmake\v4.3.4\bin\cmake.exe"
if not exist "%CMAKE%" for /d %%D in ("%SDK%\cmake\*") do if exist "%%D\bin\cmake.exe" set "CMAKE=%%D\bin\cmake.exe"

set "NINJA_DIR=%SDK%\ninja\v1.13.2"
if not exist "%NINJA_DIR%\ninja.exe" for /d %%D in ("%SDK%\ninja\*") do if exist "%%D\ninja.exe" set "NINJA_DIR=%%D"
set "NINJA_EXE=%NINJA_DIR%\ninja.exe"

set "PICOTOOL_DIR=%SDK%\picotool\2.3.1\picotool"
set "PICOTOOL=%PICOTOOL_DIR%\picotool.exe"
if not exist "%PICOTOOL%" for /d %%D in ("%SDK%\picotool\*") do if exist "%%D\picotool\picotool.exe" (
    set "PICOTOOL_DIR=%%D\picotool"
    set "PICOTOOL=%%D\picotool\picotool.exe"
)

set "PICO_SDK_PATH=%SDK%\sdk\2.3.1"
if not exist "%PICO_SDK_PATH%\pico_sdk_init.cmake" for /d %%D in ("%SDK%\sdk\*") do if exist "%%D\pico_sdk_init.cmake" set "PICO_SDK_PATH=%%D"

set "PICO_TOOLCHAIN_PATH=%SDK%\toolchain\15_2_Rel1"
if not exist "%PICO_TOOLCHAIN_PATH%\bin\arm-none-eabi-objcopy.exe" for /d %%D in ("%SDK%\toolchain\*") do if exist "%%D\bin\arm-none-eabi-objcopy.exe" set "PICO_TOOLCHAIN_PATH=%%D"
set "OBJCOPY=%PICO_TOOLCHAIN_PATH%\bin\arm-none-eabi-objcopy.exe"

set "PIOASM_DIR=%SDK%\tools\2.3.1\pioasm"
if not exist "%PIOASM_DIR%" for /d %%D in ("%SDK%\tools\*") do if exist "%%D\pioasm" set "PIOASM_DIR=%%D\pioasm"

set "PY=%~dp0dashboard\.venv\Scripts\python.exe"
if not exist "%PY%" (
    where py >nul 2>&1
    if not errorlevel 1 (
        set "PY=py"
    ) else (
        set "PY=python"
    )
)
set "PATH=%NINJA_DIR%;%PATH%"

set "TARGET=BangTaiPhanLoai"
set "BUILD=1"
if /i "%~1"=="servo"   set "TARGET=TestServoTram1"
if /i "%~1"=="servo2"  set "TARGET=TestTwoServos"
if /i "%~1"=="tof"     set "TARGET=TestToF"
if /i "%~1"=="relay"   set "TARGET=TestRelay"
if /i "%~1"=="nobuild" set "BUILD=0"

if /i "%BUILD%"=="0" goto :after_build

if not exist "%CMAKE%" (
    echo *** Khong tim thay cmake.exe trong "%SDK%".
    pause
    exit /b 1
)
if not exist "%NINJA_EXE%" (
    echo *** Khong tim thay ninja.exe trong "%SDK%".
    pause
    exit /b 1
)
if not exist "%PICO_SDK_PATH%\pico_sdk_init.cmake" (
    echo *** Khong tim thay Pico SDK trong "%SDK%".
    pause
    exit /b 1
)

if not defined PEGATRON_WIFI_SSID (
    "%PY%" -c "import ast,glob,os; q=chr(34); keys={'PEGATRON_WIFI_SSID','PEGATRON_WIFI_PASSWORD','PEGATRON_BROKER_IPV4','PEGATRON_BROKER_PORT','PEGATRON_MQTT_PASSWORD'}; cands=[p for p in [r'build\pegatron_local_config.h']+sorted(glob.glob(r'build-dashboard\cmake-*\pegatron_local_config.h'),key=os.path.getmtime,reverse=True) if os.path.isfile(p)]; vals={}; [vals.update({sp[1]: str(ast.literal_eval(sp[2].strip()))}) for p in reversed(cands) for ln in open(p,encoding='utf-8') for sp in [ln.split(None,2)] if len(sp)==3 and sp[0]=='#define' and sp[1] in keys and str(ast.literal_eval(sp[2].strip()))]; mp={'PEGATRON_WIFI_SSID':'PEGATRON_WIFI_SSID','PEGATRON_WIFI_PASSWORD':'PEGATRON_WIFI_PASSWORD','PEGATRON_BROKER_IPV4':'PEGATRON_BROKER_IPV4','PEGATRON_MQTT_PORT':'PEGATRON_BROKER_PORT','PEGATRON_MQTT_PASSWORD':'PEGATRON_MQTT_PASSWORD'}; out=[f'set {q}{ek}={vals[vk].replace(chr(37),chr(37)*2)}{q}' for ek,vk in mp.items() if vals.get(vk)] if vals.get('PEGATRON_WIFI_SSID') else []; open(os.path.join(os.environ['TEMP'],'pico_net_env.bat'),'w',encoding='utf-8').write('\n'.join(out)+'\n') if out else None"
    if exist "%TEMP%\pico_net_env.bat" (
        call "%TEMP%\pico_net_env.bat"
        del /q "%TEMP%\pico_net_env.bat" >nul 2>&1
    )
)

set "NEED_CONFIGURE=0"
if not exist "build\CMakeCache.txt" set "NEED_CONFIGURE=1"
if exist "build\CMakeCache.txt" (
    "%PY%" -c "import os,re,sys; t=open(r'build\CMakeCache.txt',encoding='utf-8',errors='replace').read(); m=re.search(r'^PICO_SDK_PATH:PATH=(.+)$',t,re.M); sys.exit(0 if m and os.path.normcase(os.path.normpath(m.group(1).strip()))==os.path.normcase(os.path.normpath(r'%PICO_SDK_PATH%')) else 1)" >nul 2>&1
    if errorlevel 1 (
        rmdir /s /q build >nul 2>&1
        set "NEED_CONFIGURE=1"
    )
)
if not exist "build\pegatron_local_config.h" set "NEED_CONFIGURE=1"
if "%NEED_CONFIGURE%"=="0" if defined PEGATRON_WIFI_SSID (
    "%PY%" -c "import ast,os,sys; keys={'PEGATRON_WIFI_SSID','PEGATRON_BROKER_IPV4'}; d={sp[1]:str(ast.literal_eval(sp[2].strip())) for ln in open(r'build\pegatron_local_config.h',encoding='utf-8') for sp in [ln.split(None,2)] if len(sp)==3 and sp[0]=='#define' and sp[1] in keys}; sys.exit(0 if d.get('PEGATRON_WIFI_SSID')==os.environ.get('PEGATRON_WIFI_SSID','') and d.get('PEGATRON_BROKER_IPV4')==os.environ.get('PEGATRON_BROKER_IPV4','') else 1)" >nul 2>&1
    if errorlevel 1 set "NEED_CONFIGURE=1"
)

if "%NEED_CONFIGURE%"=="1" (
    echo === CONFIGURE build ^(SDK: %SDK%^) ===
    set "CMAKE_EXTRA="
    if exist "%PIOASM_DIR%" set CMAKE_EXTRA=-Dpioasm_DIR="%PIOASM_DIR%"
    if exist "%PICOTOOL_DIR%" (
        if defined CMAKE_EXTRA (
            set CMAKE_EXTRA=%CMAKE_EXTRA% -Dpicotool_DIR="%PICOTOOL_DIR%"
        ) else (
            set CMAKE_EXTRA=-Dpicotool_DIR="%PICOTOOL_DIR%"
        )
    )
    "%CMAKE%" -S . -B build -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA_EXE%" -DPICO_SDK_PATH="%PICO_SDK_PATH%" -DPICO_TOOLCHAIN_PATH="%PICO_TOOLCHAIN_PATH%" -DPICO_BOARD=pico2_w %CMAKE_EXTRA%
    if errorlevel 1 goto :build_err
)

echo === BUILD %TARGET% ===
set "BEFORE_NS=0"
if exist "build\%TARGET%.elf" "%PY%" -c "import os; open(r'%TEMP%\pico_elf_ts.txt','w').write(str(os.stat(r'build/%TARGET%.elf').st_mtime_ns))" & set /p BEFORE_NS=<"%TEMP%\pico_elf_ts.txt"
"%CMAKE%" --build build --target %TARGET%
if %errorlevel% EQU 0 goto :after_build

if not exist "build\%TARGET%.elf" goto :build_err
"%PICOTOOL%" version >nul 2>&1
if %errorlevel% EQU 0 goto :build_err
"%PY%" -c "import os,sys; sys.exit(0 if os.stat(r'build/%TARGET%.elf').st_mtime_ns > int('%BEFORE_NS%') else 1)"
if %errorlevel% NEQ 0 goto :build_err

echo [!] picotool.exe bi Device Guard chan; dang dong goi UF2 bang arm-none-eabi-objcopy...
"%OBJCOPY%" -Obinary "build\%TARGET%.elf" "build\%TARGET%.bin"
if %errorlevel% NEQ 0 goto :build_err
"%PY%" -c "import struct; data=open(r'build/%TARGET%.bin','rb').read(); b0=struct.pack('<IIIIIIII',0x0A324655,0x9E5D5157,0x0000A000,0x10FFFF00,256,0,2,0xE48BFF57)+b'\xEF'*256+bytes.fromhex('04e35799')+b'\x00'*216+struct.pack('<I',0x0AB16F30); n=(len(data)+255)//256; uf2=b''.join([b0]+[struct.pack('<IIIIIIII',0x0A324655,0x9E5D5157,0x00002000,0x10000000+i*256,256,i,n,0xE48BFF59)+data[i*256:(i+1)*256].ljust(256,b'\x00')+b'\x00'*220+struct.pack('<I',0x0AB16F30) for i in range(n)]); open(r'build/%TARGET%.uf2','wb').write(uf2); print(f'UF2 OK: {len(uf2)} bytes ({len(uf2)//512} blocks)')"
if %errorlevel% NEQ 0 goto :build_err
goto :after_build

:build_err
echo.
echo *** BUILD LOI - khong nap.
pause
exit /b 1

:after_build
set "UF2=build\%TARGET%.uf2"
if not exist "%UF2%" if /i "%BUILD%"=="0" if /i "%TARGET%"=="BangTaiPhanLoai" if exist "build-dashboard\%TARGET%.uf2" set "UF2=build-dashboard\%TARGET%.uf2"
if not exist "%UF2%" if /i "%BUILD%"=="0" if exist "%TARGET%.uf2" set "UF2=%TARGET%.uf2"
if not exist "%UF2%" ( echo Khong thay %UF2% & pause & exit /b 1 )

echo === NAP %UF2% ===
"%PICOTOOL%" version >nul 2>&1
if not %errorlevel% EQU 0 goto :bootsel_copy
rem Cach 1: tu reset Pico vao BOOTSEL qua USB (khong can bam nut) roi nap + chay lai.
"%PICOTOOL%" load -f -x "%UF2%"
if %errorlevel% EQU 0 ( echo. & echo === XONG === & timeout /t 2 >nul & exit /b 0 )

:bootsel_copy

rem Cach 2: Pico dang o BOOTSEL (o dia RPI-RP2 / RP2350) -> copy UF2.
echo Cach 1 that bai, thu tim o dia BOOTSEL...
for %%L in (D E F G H I J K L M N O P Q R S T U V W X Y Z) do (
    if exist "%%L:\INFO_UF2.TXT" (
        copy /y "%UF2%" "%%L:\" >nul
        echo === XONG: da copy vao %%L: ===
        timeout /t 2 >nul
        exit /b 0
    )
)

echo.
echo *** Khong nap duoc. Giu nut BOOTSEL, cam USB (hoac bam RESET), roi chay lai file nay.
echo     Neu cong COM dang bi monitor/dashboard chiem, hay dong chung truoc.
pause
exit /b 1
