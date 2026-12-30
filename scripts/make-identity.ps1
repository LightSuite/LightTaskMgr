# Build + sign the sparse identity package (build\LightTaskMgr.identity.msix)
# from resources\shellext\ (AppxManifest.xml + Assets\). The package carries
# only the manifest; binaries resolve from the external location (install
# dir) at registration time. Signing uses a self-signed code-signing cert
# (Subject must match the manifest Publisher "CN=Daniel Khadour"), created
# once in Cert:\CurrentUser\My and exported to build\ (never committed).
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $root

function Find-SdkTool([string]$Name) {
    $bin = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (-not (Test-Path $bin)) { return $null }
    $hits = Get-ChildItem $bin -Recurse -Filter $Name -ErrorAction SilentlyContinue |
        Where-Object FullName -like "*\x64\*" |
        Sort-Object FullName -Descending
    if ($hits) { return $hits[0].FullName }
    return $null
}

$makeAppx = Find-SdkTool "makeappx.exe"
$signTool = Find-SdkTool "signtool.exe"
if (-not $makeAppx -or -not $signTool) {
    # No Windows SDK: emit empty payloads so windres still links; setup
    # treats missing identity payloads as "shell package unavailable".
    Write-Host "make-identity: Windows SDK tools not found; writing empty identity payloads"
    New-Item -ItemType File -Force "build\LightTaskMgr.identity.msix" | Out-Null
    New-Item -ItemType File -Force "build\ltm-sign.cer" | Out-Null
    exit 0
}

$subject = "CN=Daniel Khadour"
# Use X509Store/.NET directly instead of Cert:\ / New-SelfSignedCertificate: some CI
# Windows PowerShell images lack the Certificate provider (Cert: drive), which broke
# Release/CI builds with "Cannot find drive. A drive with the name 'Cert' does not exist."
$store = New-Object System.Security.Cryptography.X509Certificates.X509Store("My", "CurrentUser")
$store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadOnly)
try {
    $cert = $store.Certificates |
        Where-Object Subject -eq $subject |
        Sort-Object NotAfter -Descending |
        Select-Object -First 1
} finally {
    $store.Close()
}
if (-not $cert) {
    $rsa = [System.Security.Cryptography.RSA]::Create(2048)
    $req = New-Object System.Security.Cryptography.X509Certificates.CertificateRequest(
        $subject, $rsa,
        [System.Security.Cryptography.HashAlgorithmName]::SHA256,
        [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
    $oids = New-Object System.Security.Cryptography.OidCollection
    [void]$oids.Add((New-Object System.Security.Cryptography.Oid("1.3.6.1.5.5.7.3.3")))
    $req.CertificateExtensions.Add(
        (New-Object System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension($oids, $false)))
    $req.CertificateExtensions.Add(
        (New-Object System.Security.Cryptography.X509Certificates.X509BasicConstraintsExtension($false, $false, 0, $false)))
    $created = $req.CreateSelfSigned([DateTimeOffset]::Now.AddDays(-1), [DateTimeOffset]::Now.AddYears(10))
    $pfx = $created.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Pfx, "ltmdev")
    $flags = [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::PersistKeySet -bor
             [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::UserKeySet -bor
             [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::Exportable
    $cert = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($pfx, "ltmdev", $flags)
    $store = New-Object System.Security.Cryptography.X509Certificates.X509Store("My", "CurrentUser")
    $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
    try {
        $store.Add($cert)
    } finally {
        $store.Close()
    }
    Write-Host "make-identity: created signing cert $($cert.Thumbprint)"
}
$pfxBytes = $cert.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Pfx, "ltmdev")
[System.IO.File]::WriteAllBytes((Join-Path $root "build\ltm-sign.pfx"), $pfxBytes)
$cerBytes = $cert.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Cert)
[System.IO.File]::WriteAllBytes((Join-Path $root "build\ltm-sign.cer"), $cerBytes)

& $makeAppx pack /o /d "resources\shellext" /nv /p "build\LightTaskMgr.identity.msix"
if ($LASTEXITCODE -ne 0) { throw "makeappx failed" }
& $signTool sign /fd SHA256 /n "Daniel Khadour" /s My "build\LightTaskMgr.identity.msix" | Out-Null
if ($LASTEXITCODE -ne 0) { throw "signtool failed" }
Write-Host "make-identity: signed build\LightTaskMgr.identity.msix"
