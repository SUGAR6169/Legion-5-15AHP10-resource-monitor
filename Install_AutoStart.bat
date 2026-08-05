@echo off
echo Installing Windows Widget AutoStart...
powershell -Command "$action = New-ScheduledTaskAction -Execute 'C:\Users\munta\OneDrive\Documents\Windows widget\widget.exe'; $trigger = New-ScheduledTaskTrigger -AtLogOn; $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest; $task = New-ScheduledTask -Action $action -Principal $principal -Trigger $trigger; Register-ScheduledTask -TaskName 'Windows Widget AutoStart' -InputObject $task -Force"
echo.
echo Successfully configured Windows Widget to silently start on boot with Administrator privileges!
pause
