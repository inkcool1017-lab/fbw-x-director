param(
    [string]$TelaRoot = "D:\AI\tela",
    [int]$TelaPort = 17860,
    [switch]$StartOllama
)

$ErrorActionPreference = "Stop"
Write-Host "=== FBW-X OS Studio Shared GPU Node Launcher ===" -ForegroundColor Cyan

# 1. Detect LAN IPv4 address
$lanIp = (Get-NetIPAddress -AddressFamily IPv4 | Where-Object {
    $_.IPAddress -notlike "127.*" -and $_.IPAddress -notlike "169.254.*" -and $_.PrefixOrigin -ne "WellKnown"
} | Select-Object -First 1 -ExpandProperty IPAddress)
if (-not $lanIp) { $lanIp = "127.0.0.1" }

# 2. Check GPU
if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) {
    $gpu = & nvidia-smi --query-gpu=name,memory.total,memory.free --format=csv,noheader
    Write-Host "GPU: $gpu" -ForegroundColor Green
}

# 3. Start Ollama on LAN if requested
if ($StartOllama -and (Get-Command ollama -ErrorAction SilentlyContinue)) {
    $env:OLLAMA_HOST = "0.0.0.0:11434"
    Start-Process -FilePath "ollama" -ArgumentList "serve" -WindowStyle Minimized
    Write-Host "Ollama LAN Endpoint: http://${lanIp}:11434" -ForegroundColor Green
}

# 4. Start Tela H3 Studio on LAN if present
$bootstrap = Join-Path $TelaRoot "studio\bootstrap.ps1"
if (Test-Path $bootstrap) {
    $env:TELA_NO_BROWSER = "1"
    $env:TELA_HOST = "0.0.0.0"
    $env:TELA_PORT = "$TelaPort"
    Start-Process -FilePath "powershell.exe" -ArgumentList "-NoProfile","-ExecutionPolicy","Bypass","-File",$bootstrap -WorkingDirectory $TelaRoot -WindowStyle Minimized
    Write-Host "Tela H3 LAN Endpoint: http://${lanIp}:${TelaPort}" -ForegroundColor Green
} else {
    Write-Host "Tela bootstrap not found at $bootstrap (skipping Tela)" -ForegroundColor Yellow
}

Write-Host ""
Write-Host "Paste into FBW-X OS Onboarding Wizard -> Remote Server URLs:" -ForegroundColor Cyan
Write-Host "  http://${lanIp}:${TelaPort}, http://${lanIp}:11434, http://${lanIp}:8188"
