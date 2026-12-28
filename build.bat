@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
if not exist out mkdir out
if not "%~1"=="" if /i not "%~1"=="dinput8" goto after_dinput8
rc /nologo /fo out\mod.res src\dinput8.rc || exit /b 1
cl /nologo /W4 /O2 /MT /EHa /MP4 /LD src\dinput8_proxy.cpp src\dumper.cpp src\lobby.cpp src\session.cpp src\steamlink.cpp src\coop.cpp src\overlay.cpp src\menu.cpp src\gameart.cpp src\friendface.cpp src\ghost.cpp src\script.cpp src\foes.cpp src\boss.cpp src\story.cpp src\downed.cpp src\bag.cpp src\loot.cpp src\things.cpp src\carry.cpp src\flight.cpp src\props.cpp src\finds.cpp src\world.cpp src\ownmenu.cpp out\mod.res /Fo:out\ /Fe:out\dinput8.dll user32.lib shell32.lib bcrypt.lib d3d11.lib d3dcompiler.lib gdi32.lib /link /RELEASE /DEF:src\dinput8.def /IMPLIB:out\dinput8.lib || exit /b 1
:after_dinput8
if /i not "%~1"=="viewtest" goto after_viewtest
if not exist out\view mkdir out\view
rc /nologo /fo out\view\mod.res src\dinput8.rc || exit /b 1
cl /nologo /W3 /O2 /MT /EHa /MP8 /DBSCOOP_VIEWTEST /LD src\testbot.cpp src\dinput8_proxy.cpp src\dumper.cpp src\lobby.cpp src\session.cpp src\steamlink.cpp src\coop.cpp src\overlay.cpp src\menu.cpp src\gameart.cpp src\friendface.cpp src\ghost.cpp src\script.cpp src\foes.cpp src\boss.cpp src\story.cpp src\downed.cpp src\bag.cpp src\loot.cpp src\things.cpp src\carry.cpp src\flight.cpp src\props.cpp src\finds.cpp src\world.cpp src\locallink.cpp src\ownmenu.cpp out\view\mod.res /Fo:out\view\ /Fe:out\view\dinput8.dll user32.lib shell32.lib ws2_32.lib bcrypt.lib d3d11.lib d3dcompiler.lib gdi32.lib /link /DEF:src\dinput8.def /IMPLIB:out\view\dinput8.lib || exit /b 1
:after_viewtest
if not "%~1"=="" if /i not "%~1"=="load_test" goto after_load_test
cl /nologo /W4 /O2 /MT /EHsc test\load_test.cpp /Fo:out\ /Fe:out\load_test.exe || exit /b 1
:after_load_test
if not "%~1"=="" if /i not "%~1"=="menu_test" goto after_menu_test
if not exist out\menu mkdir out\menu
cl /nologo /W4 /O2 /MT /EHsc test\menu_test.cpp src\menu.cpp /Fo:out\menu\ /Fe:out\menu_test.exe || exit /b 1
:after_menu_test
if not "%~1"=="" if /i not "%~1"=="ghost_test" goto after_ghost_test
if not exist out\ghost mkdir out\ghost
cl /nologo /W4 /O2 /MT /EHsc test\ghost_test.cpp src\ghost.cpp src\script.cpp /Fo:out\ghost\ /Fe:out\ghost_test.exe || exit /b 1
:after_ghost_test
if not "%~1"=="" if /i not "%~1"=="steam_api" goto after_steam_api
if not exist out\fake mkdir out\fake
cl /nologo /W4 /O2 /MT /LD test\fake_steam.cpp /Fo:out\fake\ /Fe:out\fake\steam_api.dll || exit /b 1
:after_steam_api
if not "%~1"=="" if /i not "%~1"=="net_test" goto after_net_test
if not exist out\net mkdir out\net
cl /nologo /W4 /O2 /MT /EHsc test\net_test.cpp src\session.cpp src\steamlink.cpp src\locallink.cpp bcrypt.lib ws2_32.lib /Fo:out\net\ /Fe:out\net_test.exe || exit /b 1
:after_net_test
if not "%~1"=="" if /i not "%~1"=="ui_test" goto after_ui_test
if not exist out\ui mkdir out\ui
cl /nologo /W4 /O2 /MT /EHsc test\ui_test.cpp d3d11.lib user32.lib /Fo:out\ui\ /Fe:out\ui_test.exe || exit /b 1
:after_ui_test
if not "%~1"=="" if /i not "%~1"=="world_test" goto after_world_test
if not exist out\world mkdir out\world
cl /nologo /W4 /O2 /MT /EHsc test\world_test.cpp src\world.cpp shell32.lib /Fo:out\world\ /Fe:out\world_test.exe || exit /b 1
:after_world_test
if not "%~1"=="" if /i not "%~1"=="foes_test" goto after_foes_test
if not exist out\foes mkdir out\foes
cl /nologo /W4 /O2 /MT /EHsc test\foes_test.cpp /Fo:out\foes\ /Fe:out\foes_test.exe || exit /b 1
:after_foes_test
if not "%~1"=="" if /i not "%~1"=="boss_test" goto after_boss_test
if not exist out\boss mkdir out\boss
cl /nologo /W4 /O2 /MT /EHsc test\boss_test.cpp /Fo:out\boss\ /Fe:out\boss_test.exe || exit /b 1
:after_boss_test
if not "%~1"=="" if /i not "%~1"=="downed_test" goto after_downed_test
if not exist out\downed mkdir out\downed
cl /nologo /W4 /O2 /MT /EHsc test\downed_test.cpp /Fo:out\downed\ /Fe:out\downed_test.exe || exit /b 1
:after_downed_test

if not "%~1"=="" if /i not "%~1"=="bag_test" goto after_bag_test
if not exist out\bag mkdir out\bag
cl /nologo /W4 /O2 /MT /EHsc test\bag_test.cpp /Fo:out\bag\ /Fe:out\bag_test.exe || exit /b 1
:after_bag_test

if not "%~1"=="" if /i not "%~1"=="face_test" goto after_face_test
if not exist out\face mkdir out\face
cl /nologo /W4 /O2 /MT /EHsc test\face_test.cpp src\friendface.cpp d3d11.lib /Fo:out\face\ /Fe:out\face_test.exe || exit /b 1
:after_face_test
if not "%~1"=="" if /i not "%~1"=="story_test" goto after_story_test
if not exist out\story mkdir out\story
cl /nologo /W4 /O2 /MT /EHsc test\story_test.cpp /Fo:out\story\ /Fe:out\story_test.exe || exit /b 1
:after_story_test
if not "%~1"=="" if /i not "%~1"=="zip_test" goto after_zip_test
if not exist out\zip mkdir out\zip
cl /nologo /W4 /O2 /MT /EHsc test\zip_test.cpp /Fo:out\zip\ /Fe:out\zip_test.exe || exit /b 1
:after_zip_test
if /i not "%~1"=="setup" goto after_setup
if not exist out\setup mkdir out\setup
rc /nologo /fo out\setup\setup.res install\setup.rc || exit /b 1
cl /nologo /W4 /O2 /MT /EHsc install\setup.cpp out\setup\setup.res /Fo:out\setup\ "/Fe:out\BioShock Co-op.exe" user32.lib shell32.lib advapi32.lib bcrypt.lib /link /SUBSYSTEM:WINDOWS || exit /b 1
:after_setup
exit /b 0
