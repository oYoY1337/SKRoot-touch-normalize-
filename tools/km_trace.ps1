# km_trace.ps1 — 通过 COM 口控制/导出 stealth 固件的触点 trace（#KMTRACE）
# 用法（keymapper-pc 接管时会独占 COM3，先断开/关闭它）：
#   powershell -ExecutionPolicy Bypass -File tools\km_trace.ps1 -Port COM3 -Action ON
#   powershell -ExecutionPolicy Bypass -File tools\km_trace.ps1 -Port COM3 -Action DUMP -OutFile trace.txt
#   powershell -ExecutionPolicy Bypass -File tools\km_trace.ps1 -Port COM3 -Action OFF
# 串口参数：2,000,000 8N1（固件启动后 UART0 控制台切到 2 Mbps，与 kmlink 同速）
param(
    [string]$Port = 'COM3',
    [ValidateSet('ON', 'OFF', 'CLEAR', 'DUMP')][string]$Action = 'DUMP',
    [string]$OutFile = ''
)
$ErrorActionPreference = 'Stop'
$sp = New-Object System.IO.Ports.SerialPort $Port, 2000000, 'None', 8, 'One'
$sp.ReadTimeout = 300
$sp.NewLine = "`r`n"
try {
    $sp.Open()
    Start-Sleep -Milliseconds 150
    $sp.DiscardInBuffer()
    $sp.WriteLine("#KMTRACE $Action")
    $lines = New-Object System.Collections.Generic.List[string]
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $limit = if ($Action -eq 'DUMP') { 15000 } else { 3000 }
    while ($sw.ElapsedMilliseconds -lt $limit) {
        try {
            $line = $sp.ReadLine()
        } catch { continue }
        $line = $line.TrimEnd("`r")
        if ($line.StartsWith('#KMTRACE') -or $line.StartsWith('#KMT ')) {
            $lines.Add($line)
            if ($line -eq '#KMTRACE END') { break }
            if ($Action -ne 'DUMP' -and $line -like "#KMTRACE $Action*") { break }
        }
    }
    $lines | ForEach-Object { Write-Output $_ }
    if ($OutFile) { $lines | Set-Content -Path $OutFile -Encoding UTF8; Write-Output "saved $($lines.Count) lines -> $OutFile" }
} finally {
    if ($sp.IsOpen) { $sp.Close() }
}
