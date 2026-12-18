@echo off
rem FreakOut (NINE HANDS | DSP) - compilation locale du VST3 sous Windows, sans GitHub
rem Pre-requis : Visual Studio 2022 (charge "Developpement Desktop en C++"), CMake 3.22+, Git
rem JUCE 8.0.15 est telecharge automatiquement au premier lancement (ou : COMPILER_WINDOWS.bat "C:\chemin\vers\JUCE")
setlocal
cd /d "%~dp0"
set JUCEARG=
if not "%~1"=="" set JUCEARG=-DJUCE_DIR="%~1"
cmake -B build -G "Visual Studio 17 2022" -A x64 %JUCEARG%
if errorlevel 1 goto err
cmake --build build --config Release --parallel
if errorlevel 1 goto err
echo.
echo Termine : build\FreakOut_artefacts\Release\VST3\FreakOut.vst3
echo Copiez ce dossier dans C:\Program Files\Common Files\VST3 puis relancez l'analyse des plugins dans Reaper.
pause
exit /b 0
:err
echo.
echo ECHEC de la compilation (voir les messages ci-dessus).
pause
exit /b 1
