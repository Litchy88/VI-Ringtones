# Build

Needs only [Zig 0.13.0](https://ziglang.org/download/) for Windows x64. From this folder:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Zig C:\path\to\zig.exe
```

The script builds `build\VI_Ringtones.asi`, then runs the tests against a simulated game. It copies nothing into VODKA. Code comments are in French.

Memory addresses are valid for GTA VI build 1.0.2.1 only. The mod checks the build and the first bytes of every hooked function, and stays inactive on another build.
