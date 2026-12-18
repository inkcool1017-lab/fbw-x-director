param(
    [int]$Port = 18900,
    [string]$NodeName = $env:COMPUTERNAME,
    [string]$Token = ""
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Write-Host "Starting FBW-X Studio GPU Worker ($NodeName) on port $Port ..." -ForegroundColor Cyan
$argsList = @("$ScriptDir\worker_server.py", "--host", "0.0.0.0", "--port", "$Port", "--name", "$NodeName")
if ($Token) { $argsList += @("--token", "$Token") }
python @argsList
