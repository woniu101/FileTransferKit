@echo off
setlocal
where python.exe >nul 2>&1 || (echo Missing Python 3.8-3.11 on PATH & exit /b 1)
python.exe -c "import sys; sys.exit(0 if (3,8) <= sys.version_info[:2] <= (3,11) else 1)" || (echo Use Python 3.8-3.11 & exit /b 1)
python.exe -B -u "%~dp0Windows.py" package %*
if errorlevel 1 (echo FAILED & exit /b 1)
echo SUCCESS
exit /b 0
