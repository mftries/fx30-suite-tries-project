$ErrorActionPreference = "Continue"
Write-Output "[USB RESTORE] Procurando camera Sony (VID_054C) com driver Zadig (libusb-win32/WinUSB)..."

$devs = Get-PnpDevice | Where-Object {
    $_.InstanceId -match 'USB\\VID_054C&PID_' -and
    $_.InstanceId -notmatch 'PID_0336' -and
    $_.InstanceId -notmatch 'PID_02A9'
}

$fixed = 0
foreach ($d in $devs) {
    $infProp = Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue
    $inf = if ($infProp) { [string]$infProp.Data } else { "" }
    $svcProp = Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_Service' -ErrorAction SilentlyContinue
    $svc = if ($svcProp) { [string]$svcProp.Data } else { "" }

    if ($inf -match '^oem\d+\.inf$' -or $svc -match 'libusb|WinUSB') {
        Write-Output "  -> Dispositivo: $($d.InstanceId) (svc=$svc, inf=$inf)"
        & pnputil.exe /remove-device "$($d.InstanceId)" | Out-Host
        if ($inf -match '^oem\d+\.inf$') {
            & pnputil.exe /delete-driver $inf /uninstall /force | Out-Host
        }
        $fixed++
    }
}

Write-Output "[USB RESTORE] Reescaneando dispositivos USB (pnputil /scan-devices)..."
& pnputil.exe /scan-devices | Out-Host

if ($fixed -gt 0) {
    Write-Output "[USB RESTORE] Concluido! Driver USBSTOR padrao restaurado ($fixed dispositivo(s))."
    Write-Output "Se a unidade do cartao SD nao aparecer em 3s, desplugue e replugue o cabo USB da FX30."
} else {
    Write-Output "[USB RESTORE] Nenhum driver Zadig/libusb encontrado na FX30 Mass Storage (ja deve estar em USBSTOR)."
}
Start-Sleep -Seconds 3
