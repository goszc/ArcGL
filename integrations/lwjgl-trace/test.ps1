$ErrorActionPreference = "Stop"
& "$PSScriptRoot/build.ps1"
$bin = Join-Path $env:JAVA_HOME "bin"
$root = Resolve-Path (Join-Path $PSScriptRoot "../..")
$build = Join-Path $root "build/call-trace"
$test = Join-Path $build "smoke"
New-Item -ItemType Directory -Force $test | Out-Null
Push-Location $test
try {
    'package org.lwjgl.opengl; public class Fixture {
        public static long glFenceSync(int a, int b) { return 42L; }
        public static void glUseProgram(int id) {}
    }' | Set-Content -Encoding ascii Fixture.java
    'package sample;
    import org.lwjgl.opengl.Fixture;
    public class Smoke {
        public static void main(String[] args) {
            Fixture.glUseProgram(12);
            if (Fixture.glFenceSync(1, 2) != 42L) throw new AssertionError();
            System.out.println(ProcessHandle.current().pid());
        }
    }' | Set-Content -Encoding ascii Smoke.java
    & "$bin/javac.exe" -d . Fixture.java Smoke.java
    if ($LASTEXITCODE) { throw "fixture compile failed" }
    $jobPid = & "$bin/java.exe" "-javaagent:$build/arcgl-calls.jar" "-Darcgl.trace.packages=sample." "-Darcgl.trace.thread=main" sample.Smoke
    if ($LASTEXITCODE) { throw "fixture failed" }
    $lines = Get-Content "arcgl-passes/calls-$jobPid.csv"
    if ($lines.Count -ne 4 -or $lines[0] -notmatch "count=2 dropped=0 transform_errors=0" -or
        $lines[2] -notmatch "glUseProgram$" -or $lines[3] -notmatch "glFenceSync$") { throw "trace invalid" }
    Write-Output "Trace smoke passed"
} finally {
    Pop-Location
}
