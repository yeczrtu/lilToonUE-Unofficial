# uFBX 0.21.2

This directory pins the unmodified upstream uFBX 0.21.2 `ufbx.c`, `ufbx.h`, and
`LICENSE` files from [ufbx/ufbx](https://github.com/ufbx/ufbx) (tag `v0.21.2`,
commit `6ecd6177af59c82ec363356ac36c3a4245b85321`). Unreal Engine 5.8's
Interchange FBX parser uses the same release with Epic's own changes; those
changes are not included here.
The project-owned `bridge/` directory provides a small opaque C ABI over the
pinned scene.

`ufbx.c` deliberately lives outside the plugin's `Source` tree. Compiling the
large single-file implementation (or reparsing its full header) as part of the
Editor module adds substantial clean-build cost and works against normal unity
builds. `Source/ThirdParty/lilToonUfbx` is therefore an external module that
exposes only `bridge/include/lilToonUfbxBridge.h` and links the deterministic
Win64 static library at `lib/Win64/ufbx.lib`. Neither the implementation nor
the full uFBX header is part of normal Editor compilation.

UE 5.8 `BuildPlugin` copies the complete plugin directory into its HostProject
before applying `FilterPlugin.ini`, so ignored local folders such as `Saved/`
are copied too and can make AutomationTool use tens of GiB. Build distributable
plugins from a clean checkout or staging directory; filter exclusions do not
prevent that initial copy.

After loading, the bridge makes animation curves with a single key hold their
value where the file asks for "keep slope" extrapolation: such a key has no
neighbour to define a slope, and uFBX would evaluate it as zero divided by zero.

The load bridge enforces a node depth limit of 512, 1 GiB limits on both uFBX
allocators, two million allocations per allocator, and disables external-file
loading. These limits are inside the library so callers cannot omit them.

## Rebuilding the Win64 library

The checked-in library was built with Visual Studio 2022 MSVC toolset 14.40.33807
(`cl.exe` 19.40.33821); `-vcvars_ver=14.40` selects it when newer toolsets are installed.
The library records the paths of its object files, so build in a short directory
that contains no user name (here `D:\ltubuild`, which is deleted first) and pass
relative object names. The same sources and toolset reproduce the same bytes.
From a PowerShell prompt at the plugin root:

```powershell
$Ufbx = (Resolve-Path 'ThirdParty\uFBX\0.21.2').Path
$Build = 'D:\ltubuild'
Remove-Item -Recurse -Force $Build -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $Build 'bridge\include'), (Join-Path $Build 'bridge\src') | Out-Null
Copy-Item (Join-Path $Ufbx 'ufbx.c'), (Join-Path $Ufbx 'ufbx.h') $Build
Copy-Item (Join-Path $Ufbx 'bridge\include\lilToonUfbxBridge.h') (Join-Path $Build 'bridge\include')
Copy-Item (Join-Path $Ufbx 'bridge\src\lilToonUfbxBridge.cpp') (Join-Path $Build 'bridge\src')
$VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$VcVars = Join-Path (& $VsWhere -version '[17.0,18.0)' -products * -latest -property installationPath) 'VC\Auxiliary\Build\vcvars64.bat'
$Command = 'call "{0}" -vcvars_ver=14.40 >nul && cd /d "{1}" && cl.exe /nologo /c /TC /O2 /MD /W0 /utf-8 /Brepro /DNDEBUG /DUFBX_NO_STDIO=1 /D_UCRT_LEGACY_INFINITY=1 /Fo:ufbx.obj ufbx.c && cl.exe /nologo /c /TP /O2 /MD /W4 /utf-8 /Brepro /DNDEBUG /DUFBX_NO_STDIO=1 /D_UCRT_LEGACY_INFINITY=1 /Ibridge\include /Fo:lilToonUfbxBridge.obj bridge\src\lilToonUfbxBridge.cpp && lib.exe /nologo /Brepro /OUT:ufbx.lib ufbx.obj lilToonUfbxBridge.obj' -f $VcVars, $Build
& cmd.exe /d /s /c $Command
Copy-Item (Join-Path $Build 'ufbx.lib') (Join-Path $Ufbx 'lib\Win64\ufbx.lib')
```

## Pinned hashes

Text files are hashed with LF line endings, as Git stores them, so the values do
not depend on the checkout's line-ending conversion.

| File | SHA-256 |
|---|---|
| `ufbx.c` | `4BAA516619913DA54BD795CFA075412EF854EAD56C03FA5B1FF696B35CCD75F5` |
| `ufbx.h` | `D8950C56C9BD9F6B2C94EECC26B97616F595F664CB4B15D6ACE46718AB384BB4` |
| `LICENSE` | `0DD48EBADF52273C736256325C8F078C03C8BB4FACEE22A4122DE0AD3F615391` |
| `bridge/include/lilToonUfbxBridge.h` | `D0BF403A1F98F102BE7B17E9F00EB69F87044AAFEAB3CF5E73078A430054FC56` |
| `bridge/src/lilToonUfbxBridge.cpp` | `A528748AE146CE99AED4F2B61644DEC05480B6A0113CE33E5A7793C23133F760` |
| `lib/Win64/ufbx.lib` | `038B48F54F48CD66BED0EC29F478ACBB1482C064C0598B8F56D5AEADDCFCCA74` |

The source is licensed under either MIT or the Unlicense; see `LICENSE`.
