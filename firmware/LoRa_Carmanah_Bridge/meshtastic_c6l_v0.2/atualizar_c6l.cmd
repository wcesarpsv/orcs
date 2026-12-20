@echo off
setlocal
cd /d "%~dp0"
py -m venv .venv
if errorlevel 1 goto failed
.venv\Scripts\python.exe -m pip install "esptool>=5,<6"
if errorlevel 1 goto failed
set jackpot_port=COM36
set /p jackpot_port=Porta USB do C6L [COM36, Enter para manter]: 
.venv\Scripts\python.exe flash_c6l.py --port "%jackpot_port%"
if errorlevel 1 goto failed
echo Atualizacao concluida. Agora execute iniciar_loop.cmd.
pause
exit /b
:failed
echo Atualizacao nao concluida. Confira a porta USB, o Python e a mensagem acima.
pause

