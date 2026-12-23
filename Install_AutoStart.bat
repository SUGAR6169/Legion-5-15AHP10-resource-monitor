@echo off
echo Installing Resource Monitor AutoStart...
set "WIDGET=%~dp0Resource Monitor.exe"
if not exist "%WIDGET%" (
    echo Resource Monitor.exe is missing. Run compile.bat first.
    pause
    exit /b 1
)
powershell -NoProfile -Command "$ErrorActionPreference = 'Stop'; $action = New-ScheduledTaskAction -Execute $env:WIDGET; $trigger = New-ScheduledTaskTrigger -AtLogOn; $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest; $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1); $task = New-ScheduledTask -Action $action -Principal $principal -Trigger $trigger -Settings $settings; Register-ScheduledTask -TaskName 'Resource Monitor AutoStart' -InputObject $task -Force; Unregister-ScheduledTask -TaskName 'Windows Widget AutoStart' -Confirm:$false -ErrorAction SilentlyContinue"
echo.
if errorlevel 1 (
    echo Could not set up AutoStart. Right-click this file and choose "Run as administrator".
) else (
    echo Successfully configured Resource Monitor to silently start on boot with Administrator privileges!
)
pause
