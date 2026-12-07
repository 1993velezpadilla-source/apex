@echo off
setlocal
if not "%~1"=="audio-render" if not "%~1"=="audio-suite" if not "%~1"=="audio-host-check" if not "%~1"=="audio-campaign" if not "%~1"=="audio-native-suite" (
  echo Usage: rea-audio.cmd audio-render, audio-suite, audio-host-check audio-campaign or audio-native-suite [options] 1>&2
  exit /b 2
)
set "PY=%~dp0..\..\runtime\python312\python.exe"
if defined REA_AUDIO_PYTHON set "PY=%REA_AUDIO_PYTHON%"
if not exist "%PY%" (
  echo Bundled Python runtime missing. 1>&2
  exit /b 2
)
"%PY%" "%~dp0audio-render-entry.py" %*
exit /b %errorlevel%