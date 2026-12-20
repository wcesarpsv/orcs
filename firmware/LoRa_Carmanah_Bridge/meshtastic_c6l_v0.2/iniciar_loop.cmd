@echo off
setlocal
cd /d "%~dp0"
if not exist .venv\Scripts\python.exe py -m venv .venv
if errorlevel 1 goto failed
.venv\Scripts\python.exe -m pip install -r requirements.txt
if errorlevel 1 goto failed
set jackpot_host=192.168.2.81
set /p jackpot_host=IP do Heltec TH01 [192.168.2.81, Enter para manter]: 
.venv\Scripts\python.exe -u sender_panel.py --host "%jackpot_host%" --loop
pause
exit /b
:failed
echo Confira o Python e a mensagem acima.
pause
