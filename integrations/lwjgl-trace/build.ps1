$ErrorActionPreference = "Stop"
$bin = Join-Path $env:JAVA_HOME "bin"
$root = Resolve-Path (Join-Path $PSScriptRoot "../..")
$build = Join-Path $root "build/call-trace"
New-Item -ItemType Directory -Force $build | Out-Null
$mf = Join-Path $build "MANIFEST.MF"
@("Premain-Class: dev.arcgl.trace.CallTrace", "Boot-Class-Path: arcgl-calls.jar", "") | Set-Content $mf -Encoding ascii
& "$bin/javac.exe" --release 25 -d $build "$PSScriptRoot/CallTrace.java"
if ($LASTEXITCODE) { throw "javac failed" }
& "$bin/jar.exe" --create --file "$build/arcgl-calls.jar" --manifest $mf -C $build dev
if ($LASTEXITCODE) { throw "jar failed" }
