@echo off
setlocal
cd /d "%~dp0"
py -m venv .venv
if errorlevel 1 goto failed
.venv\Scripts\python.exe -m pip install -r requirements.txt
if errorlevel 1 goto failed
.venv\Scripts\python.exe sender_panel.py
pause
exit /b
:failed
echo Confira o Python e a mensagem acima.
pause

