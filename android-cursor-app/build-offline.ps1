# build-offline.ps1 — 没有 Android SDK 时，用「JDK + 从 Maven 下的工具」手工编译 HID 光标 APK。
# 依赖目录（默认 ..\.tmp\android-build，可用 -Deps 指定）里要有：
#   jdk\jdk-17.x\bin\{java,javac,keytool}.exe             （Tsinghua Adoptium 17 zip 解压）
#   android-all.jar    org.robolectric:android-all:14-robolectric-10818077（当 android.jar 用：含类 + resources.arsc）
#   aapt2.jar          从 Aliyun Google Maven 的 aapt2-8.7.3-12006047-windows.jar 解出的 aapt2.exe 放 bt\aapt2.exe
#   r8.jar             com.android.tools:r8:8.7.18（java -cp r8.jar com.android.tools.r8.D8）
#   apksig.jar         com.android.tools.build:apksig:8.0.2
#   sign\Sign.class    用 apksig 的 ApkSigner 打 v2 签名的小程序（见 README）
param([string]$Deps = (Join-Path $PSScriptRoot '..\.tmp\android-build'))
$ErrorActionPreference = 'Stop'
$app = $PSScriptRoot
$jdkdir = Get-ChildItem (Join-Path $Deps 'jdk') -Directory | Select-Object -First 1
$jdk = Join-Path $jdkdir.FullName 'bin'
$aapt2 = Join-Path $Deps 'bt\aapt2.exe'
$jar = Join-Path $Deps 'android-all.jar'
$r8 = Join-Path $Deps 'r8.jar'
$apksig = Join-Path $Deps 'apksig.jar'
$signDir = Join-Path $Deps 'sign'
$ks = Join-Path $Deps 'debug.keystore'
$b = Join-Path $app 'build'
Remove-Item -Recurse -Force $b -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$b\gen", "$b\classes", "$b\dex" | Out-Null
Set-Location $app
& $aapt2 link -I $jar --manifest AndroidManifest.xml --java "$b\gen" -o "$b\base.apk"
if ($LASTEXITCODE -ne 0) { throw 'aapt2 link failed' }
$src = @(Get-ChildItem src -Recurse -Filter *.java | ForEach-Object FullName) + @(Get-ChildItem "$b\gen" -Recurse -Filter *.java | ForEach-Object FullName)
& "$jdk\javac.exe" -nowarn -Xlint:-options -encoding UTF-8 -source 11 -target 11 -classpath $jar -d "$b\classes" @src
if ($LASTEXITCODE -ne 0) { throw 'javac failed' }
$cls = @(Get-ChildItem "$b\classes" -Recurse -Filter *.class | ForEach-Object FullName)
& "$jdk\java.exe" -Xmx1g -cp $r8 com.android.tools.r8.D8 --min-api 26 --lib $jar --output "$b\dex" @cls
if ($LASTEXITCODE -ne 0) { throw 'd8 failed' }
# 组装 unsigned.apk（manifest + resources.arsc + classes.dex）；resources.arsc 必须保持 STORED + 4 字节对齐
& (Get-Command python -ErrorAction Stop).Source -c @"
import zipfile,sys
app=sys.argv[1]; b=app+r'\build'
zi=zipfile.ZipFile(b+r'\base.apk'); zo=zipfile.ZipFile(b+r'\unsigned.apk','w')
for i in zi.infolist(): zo.writestr(i, zi.read(i.filename))
zo.write(b+r'\dex\classes.dex','classes.dex',compress_type=zipfile.ZIP_DEFLATED)
zo.close(); zi.close()
"@ $app
if ($LASTEXITCODE -ne 0) { throw 'zip failed' }
if (-not (Test-Path $ks)) { & "$jdk\keytool.exe" -genkeypair -keystore $ks -storepass android -keypass android -alias key -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=Debug' }
New-Item -ItemType Directory -Force $signDir | Out-Null
& "$jdk\javac.exe" -encoding UTF-8 -cp $apksig -d $signDir (Join-Path $app 'signer\Sign.java')
if ($LASTEXITCODE -ne 0) { throw 'signer compile failed' }
& "$jdk\java.exe" -cp "$apksig;$signDir" Sign $ks "$b\unsigned.apk" "$b\hid-cursor.apk"
if ($LASTEXITCODE -ne 0) { throw 'sign failed' }
Get-Item "$b\hid-cursor.apk" | Select-Object Length
