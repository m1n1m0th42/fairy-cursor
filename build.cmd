@echo off
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
set WPF=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\WPF
"%CSC%" /nologo /target:winexe /optimize+ /platform:x64 /out:FairyCursor.exe /r:System.Drawing.dll /r:System.Windows.Forms.dll "/r:%WPF%\UIAutomationClient.dll" "/r:%WPF%\UIAutomationTypes.dll" "/r:%WPF%\WindowsBase.dll" FairyCursor.cs
if errorlevel 1 exit /b 1
echo Built FairyCursor.exe
