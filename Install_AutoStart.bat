@echo off
echo Installing Windows Widget AutoStart...
set "WIDGET=%~dp0widget.exe"
powershell -NoProfile -Command "$ErrorActionPreference = 'Stop'; $action = New-ScheduledTaskAction -Execute $env:WIDGET; $trigger = New-ScheduledTaskTrigger -AtLogOn; $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest; $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1); $task = New-ScheduledTask -Action $action -Principal $principal -Trigger $trigger -Settings $settings; Register-ScheduledTask -TaskName 'Windows Widget AutoStart' -InputObject $task -Force"
echo.
if errorlevel 1 (
    echo Could not set up AutoStart. Right-click this file and choose "Run as administrator".
) else (
    echo Successfully configured Windows Widget to silently start on boot with Administrator privileges!
)
pause
