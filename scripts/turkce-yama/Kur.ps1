<#
  Veyra Türkçe yaması

  Resmî Veyra kurulumundaki veyra_qml_ui.exe dosyasını bu klasördeki Türkçe
  derlemeyle değiştirir. Özgün dosya "veyra_qml_ui.exe.orijinal" adıyla yanında
  saklanır. -GeriAl ile özgün dosya geri konur.

  Kullanım (normalde Kur.bat / Geri-Al.bat çağırır):
    Kur.ps1 [-Hedef <Veyra klasörü>] [-GeriAl] [-Sessiz]
#>
[CmdletBinding()]
param(
    [string]$Hedef,
    [switch]$GeriAl,
    [switch]$Sessiz
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}

$YamaSurumu = '2.2.2'
$ProgramAdi = 'veyra_qml_ui.exe'
$YedekEki = '.orijinal'
$BetikYolu = $PSCommandPath
$Burasi = Split-Path -Parent $BetikYolu
$YeniExe = Join-Path $Burasi $ProgramAdi

function Yaz([string]$Metin, [string]$Renk = 'Gray') { Write-Host $Metin -ForegroundColor $Renk }

function Bitir([int]$Kod) {
    if (-not $Sessiz) { Write-Host ''; Read-Host 'Kapatmak için Enter tuşuna basın' | Out-Null }
    exit $Kod
}

function Hata([string]$Metin) {
    Yaz ''
    Yaz "HATA: $Metin" 'Red'
    Bitir 1
}

function Sor([string]$Soru) {
    if ($Sessiz) { return $true }
    $cevap = Read-Host "$Soru (E/H)"
    return $cevap -match '^(e|evet|y|yes)$'
}

function Ayni-Yol([string]$A, [string]$B) {
    try {
        return [IO.Path]::GetFullPath($A).TrimEnd('\') -ieq [IO.Path]::GetFullPath($B).TrimEnd('\')
    } catch { return $false }
}

# --- Veyra klasörünü bul -----------------------------------------------------
function Aday-Klasorler {
    $adaylar = [System.Collections.Generic.List[string]]::new()
    # 1) Çalışan Veyra
    foreach ($ad in 'veyra_qml_ui', 'Veyra') {
        foreach ($p in @(Get-Process -Name $ad -ErrorAction SilentlyContinue)) {
            try { if ($p.Path) { $adaylar.Add((Split-Path -Parent $p.Path)) } } catch {}
        }
    }
    # 2) Kurulum kayıtları
    $anahtarlar = @(
        'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
    )
    foreach ($k in $anahtarlar) {
        foreach ($g in @(Get-ItemProperty -Path $k -ErrorAction SilentlyContinue)) {
            if ($g.DisplayName -notlike '*Veyra*') { continue }
            if ($g.InstallLocation) { $adaylar.Add($g.InstallLocation.Trim('"')) }
            if ($g.DisplayIcon) {
                $ikon = ($g.DisplayIcon -split ',')[0].Trim('"')
                if ($ikon) { $adaylar.Add((Split-Path -Parent $ikon)) }
            }
        }
    }
    # 3) Bilinen yerler
    foreach ($kok in @($env:LOCALAPPDATA, "$env:LOCALAPPDATA\Programs", $env:ProgramFiles, ${env:ProgramFiles(x86)}, "$env:USERPROFILE\Desktop", "$env:USERPROFILE\Downloads", 'C:\', 'D:\', 'E:\')) {
        if (-not $kok -or -not (Test-Path -LiteralPath $kok)) { continue }
        foreach ($d in @(Get-ChildItem -LiteralPath $kok -Directory -Filter '*Veyra*' -ErrorAction SilentlyContinue)) {
            $adaylar.Add($d.FullName)
        }
    }
    return $adaylar | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -Unique
}

function Programlari-Bul([string]$Kok) {
    $liste = @(Get-ChildItem -LiteralPath $Kok -Recurse -Depth 3 -File -Filter $ProgramAdi -ErrorAction SilentlyContinue |
        Where-Object { -not (Ayni-Yol $_.DirectoryName $Burasi) } |
        Where-Object { -not (Test-Path -LiteralPath (Join-Path $_.DirectoryName 'CI-BUILD.txt')) })
    return $liste
}

function Program-Sec([string]$Kok) {
    $liste = Programlari-Bul $Kok
    if ($liste.Count -eq 0) { return $null }
    if ($liste.Count -eq 1) { return $liste[0].FullName }
    # Taşınabilir sürüm: current-version.txt etkin sürüm klasörünü söyler.
    $durum = Join-Path $Kok 'current-version.txt'
    if (Test-Path -LiteralPath $durum) {
        $etkin = (Get-Content -LiteralPath $durum -TotalCount 1).Trim()
        $eslesen = $liste | Where-Object { $_.Directory.Name -eq $etkin -or $_.DirectoryName -like "*\$etkin" } | Select-Object -First 1
        if ($eslesen) { return $eslesen.FullName }
    }
    return ($liste | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}

function Klasor-Sor {
    if ($Sessiz) { return $null }
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
        $dlg.Description = 'Resmî Veyra klasörünü seçin (içinde Veyra.exe olan klasör)'
        $dlg.ShowNewFolderButton = $false
        if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $dlg.SelectedPath }
    } catch {}
    $yol = Read-Host 'Veyra klasörünün yolunu yazın'
    if ($yol) { return $yol.Trim('"') }
    return $null
}

function Hedef-Bul {
    if ($Hedef) {
        if (-not (Test-Path -LiteralPath $Hedef)) { Hata "Klasör bulunamadı: $Hedef" }
        return Program-Sec $Hedef
    }
    $bulunan = @()
    foreach ($k in Aday-Klasorler) {
        $p = Program-Sec $k
        if ($p -and ($bulunan -notcontains $p)) { $bulunan += $p }
    }
    if ($GeriAl) {
        $bulunan = @($bulunan | Where-Object { Test-Path -LiteralPath ($_ + $YedekEki) })
    }
    if ($bulunan.Count -eq 1) { return $bulunan[0] }
    if ($bulunan.Count -gt 1) {
        Yaz 'Birden fazla Veyra bulundu:' 'Yellow'
        for ($i = 0; $i -lt $bulunan.Count; $i++) { Yaz ("  [{0}] {1}" -f ($i + 1), $bulunan[$i]) }
        if ($Sessiz) { return $bulunan[0] }
        $secim = Read-Host 'Hangisi? (numara)'
        $n = 0
        if ([int]::TryParse($secim, [ref]$n) -and $n -ge 1 -and $n -le $bulunan.Count) { return $bulunan[$n - 1] }
        Hata 'Geçerli bir numara seçilmedi.'
    }
    Yaz 'Veyra otomatik bulunamadı. Klasörünü seçin.' 'Yellow'
    $secilen = Klasor-Sor
    if (-not $secilen) { return $null }
    return Program-Sec $secilen
}

# --- Yardımcılar -------------------------------------------------------------
function Surum([string]$Yol) {
    try {
        $v = (Get-Item -LiteralPath $Yol).VersionInfo
        if ($v.ProductVersion) { return $v.ProductVersion.Trim() }
        if ($v.FileVersion) { return $v.FileVersion.Trim() }
    } catch {}
    return ''
}

function Veyra-Kapat {
    $calisan = @(Get-Process -Name 'veyra_qml_ui', 'Veyra' -ErrorAction SilentlyContinue)
    if ($calisan.Count -eq 0) { return }
    Yaz 'Veyra şu an açık.' 'Yellow'
    if (-not (Sor 'Veyra kapatılsın mı? (oynatma/kayıt varsa durur)')) { Hata 'Önce Veyra''yı kapatın, sonra yeniden çalıştırın.' }
    foreach ($p in $calisan) { try { [void]$p.CloseMainWindow() } catch {} }
    $son = (Get-Date).AddSeconds(15)
    while ((Get-Date) -lt $son -and @(Get-Process -Name 'veyra_qml_ui', 'Veyra' -ErrorAction SilentlyContinue).Count -gt 0) {
        Start-Sleep -Milliseconds 500
    }
    if (@(Get-Process -Name 'veyra_qml_ui', 'Veyra' -ErrorAction SilentlyContinue).Count -gt 0) {
        Hata 'Veyra kapanmadı. Elle kapatıp yeniden deneyin.'
    }
}

function Yazilabilir([string]$Klasor) {
    $deneme = Join-Path $Klasor ('.veyra-tr-yazma-' + [guid]::NewGuid().ToString('N'))
    try { [IO.File]::WriteAllText($deneme, 'x'); Remove-Item -LiteralPath $deneme -Force; return $true } catch { return $false }
}

function Yonetici-Olarak-Yeniden([string]$Klasor) {
    $prinsip = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if ($prinsip.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        Hata "Bu klasöre yazılamıyor: $Klasor"
    }
    Yaz 'Bu klasör yönetici izni istiyor; Windows onay penceresi açılacak.' 'Yellow'
    $argumanlar = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$BetikYolu`"", '-Hedef', "`"$Klasor`"")
    if ($GeriAl) { $argumanlar += '-GeriAl' }
    if ($Sessiz) { $argumanlar += '-Sessiz' }
    try {
        Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList ($argumanlar -join ' ') -Wait
    } catch { Hata 'Yönetici izni verilmedi.' }
    exit 0
}

# --- Ana akış ----------------------------------------------------------------
Yaz ''
if ($GeriAl) { Yaz 'Veyra Türkçe yaması · geri alma' 'Cyan' } else { Yaz "Veyra Türkçe yaması · Veyra $YamaSurumu için" 'Cyan' }
Yaz ''

if (-not $GeriAl -and -not (Test-Path -LiteralPath $YeniExe)) {
    Hata "Bu klasörde $ProgramAdi yok. Zip dosyasını önce bir klasöre çıkarın, sonra Kur.bat'ı oradan çalıştırın."
}

$hedefExe = Hedef-Bul
if (-not $hedefExe) { Hata 'Resmî Veyra kurulumu bulunamadı. Veyra 2.2.2''yi resmî sayfasından kurun ya da klasörünü elle seçin.' }
$hedefKlasor = Split-Path -Parent $hedefExe
$yedek = $hedefExe + $YedekEki
Yaz "Veyra bulundu: $hedefKlasor" 'Green'

if (-not (Yazilabilir $hedefKlasor)) { Yonetici-Olarak-Yeniden ((Get-Item -LiteralPath $hedefKlasor).FullName) }

Veyra-Kapat

$eklenenListe = Join-Path $hedefKlasor 'turkce-yama-eklenen.txt'
$EkKlasor = Join-Path $Burasi 'ek'

function Eklenenleri-Oku {
    if (-not (Test-Path -LiteralPath $eklenenListe)) { return @() }
    return @(Get-Content -LiteralPath $eklenenListe | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '[\\/:]' })
}

if ($GeriAl) {
    $eklenen = Eklenenleri-Oku
    if (-not (Test-Path -LiteralPath $yedek) -and $eklenen.Count -eq 0) {
        Hata "Yedek bulunamadı: $yedek. Yama bu klasöre kurulmamış olabilir."
    }
    if (Test-Path -LiteralPath $yedek) {
        Copy-Item -LiteralPath $yedek -Destination $hedefExe -Force
        Remove-Item -LiteralPath $yedek -Force
    }
    foreach ($ad in $eklenen) {
        Remove-Item -LiteralPath (Join-Path $hedefKlasor $ad) -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $eklenenListe, (Join-Path $hedefKlasor 'turkce-yama.txt') -Force -ErrorAction SilentlyContinue
    Yaz ''
    Yaz ("Tamam: özgün Veyra geri yüklendi ({0} ek dosya kaldırıldı)." -f $eklenen.Count) 'Green'
    Bitir 0
}

# Sürüm kontrolü: yama yalnızca aynı sürümün dosyalarıyla güvenli.
if (-not (Test-Path -LiteralPath $yedek)) {
    $mevcut = Surum $hedefExe
    if ($mevcut -and -not $mevcut.StartsWith($YamaSurumu)) {
        Yaz "Uyarı: kurulu Veyra sürümü $mevcut, bu yama $YamaSurumu için hazırlandı." 'Yellow'
        Yaz 'Farklı sürümde program açılmayabilir ya da bazı özellikler bozulabilir.' 'Yellow'
        if (-not (Sor 'Yine de devam edilsin mi?')) { Hata 'İptal edildi.' }
    }
}

# Türkçe derlemenin istediği ama resmî pakette olmayan DLL'ler: yalnızca eksik olanlar eklenir,
# var olan hiçbir dosyanın üzerine yazılmaz. Geri-Al bunları listeden bulup siler.
$eklenen = [System.Collections.Generic.List[string]]::new()
foreach ($ad in Eklenenleri-Oku) { $eklenen.Add($ad) }
$yeniEklenen = 0
if (Test-Path -LiteralPath $EkKlasor) {
    foreach ($dll in @(Get-ChildItem -LiteralPath $EkKlasor -File -Filter '*.dll')) {
        $hedefDll = Join-Path $hedefKlasor $dll.Name
        if (Test-Path -LiteralPath $hedefDll) { continue }
        Copy-Item -LiteralPath $dll.FullName -Destination $hedefDll
        try { Unblock-File -LiteralPath $hedefDll } catch {}
        if (-not $eklenen.Contains($dll.Name)) { $eklenen.Add($dll.Name) }
        $yeniEklenen++
    }
}
if ($eklenen.Count -gt 0) { $eklenen | Set-Content -LiteralPath $eklenenListe -Encoding UTF8 }
if ($yeniEklenen -gt 0) { Yaz "$yeniEklenen eksik dosya eklendi." 'Gray' }

$yeniHash = (Get-FileHash -LiteralPath $YeniExe -Algorithm SHA256).Hash
if ((Test-Path -LiteralPath $hedefExe) -and ((Get-FileHash -LiteralPath $hedefExe -Algorithm SHA256).Hash -eq $yeniHash)) {
    Yaz ''
    Yaz 'Türkçe yama zaten kurulu.' 'Green'
    Bitir 0
}

if (Test-Path -LiteralPath $yedek) {
    Yaz 'Önceki özgün yedek korunuyor (veyra_qml_ui.exe.orijinal).' 'Gray'
} else {
    Copy-Item -LiteralPath $hedefExe -Destination $yedek
    Yaz "Özgün program yedeklendi: $ProgramAdi$YedekEki" 'Gray'
}

Copy-Item -LiteralPath $YeniExe -Destination $hedefExe -Force
try { Unblock-File -LiteralPath $hedefExe } catch {}
if ((Get-FileHash -LiteralPath $hedefExe -Algorithm SHA256).Hash -ne $yeniHash) {
    Copy-Item -LiteralPath $yedek -Destination $hedefExe -Force
    Hata 'Dosya doğru kopyalanamadı; özgün program geri konuldu.'
}

@(
    'Veyra Türkçe yaması kuruldu.'
    "Tarih: $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
    "Yama SHA256: $yeniHash"
    'Geri almak için yamanın klasöründeki Geri-Al.bat dosyasını çalıştırın.'
) | Set-Content -LiteralPath (Join-Path $hedefKlasor 'turkce-yama.txt') -Encoding UTF8

Yaz ''
Yaz 'Tamam: Veyra artık Türkçe.' 'Green'
Yaz 'Veyra''yı her zamanki gibi açın. Dil Türkçe değilse: Ayarlar -> Arayüz dili -> Türkçe.'
Yaz 'Veyra kendini güncellerse yama kalkar; yeni sürüm için yamayı yeniden kurmak gerekir.'
Bitir 0
