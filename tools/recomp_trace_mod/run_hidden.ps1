param(
    [Parameter(Mandatory = $true)][string]$Folder,    # a STAND-IN copy of the recomp folder (skate3.exe, rexruntime.dll, XInput1_4.dll, Mods\, game / dlc as junctions)
    [Parameter(Mandatory = $true)][string]$UserData,  # a COPY of %APPDATA%\skate3 without its cache folder
    [int]$Seconds = 80,
    [string]$Extra = ''
)
# Unattended check of the trace mod in the real TU3 recomp: no window (its own hidden desktop; --headless alone still
# creates the presenter), no sound (audio_mute + an unavailable SDL audio driver -> the runtime's silent fallback), no pad
# (TU3_TRACE_NO_PAD: the mod reports every pad unplugged) and its own user data, so the real save and settings.toml are
# never read or written. The front end's background world ticks a Player about 20 s after start without any input, which
# is enough to exercise the hooks. Never point -Folder at the user's own recomp folder. See README.md.
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class HiddenRun {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] struct STARTUPINFO { public int cb; public string lpReserved; public string lpDesktop; public string lpTitle; public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags; public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError; }
  [StructLayout(LayoutKind.Sequential)] struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
  [DllImport("user32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr devmode, int flags, uint access, IntPtr sa);
  [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr h);
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool CreateProcessW(string app, System.Text.StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags, IntPtr env, string cwd, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
  [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, uint code);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out uint code);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  public static string Run(string exe, string args, string cwd, string desktop, int seconds) {
    IntPtr d = CreateDesktopW(desktop, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero);
    if (d == IntPtr.Zero) return "CreateDesktop failed " + Marshal.GetLastWin32Error();
    var si = new STARTUPINFO(); si.cb = Marshal.SizeOf(typeof(STARTUPINFO)); si.lpDesktop = desktop; si.dwFlags = 1; si.wShowWindow = 0;
    PROCESS_INFORMATION pi; var cmd = new System.Text.StringBuilder("\"" + exe + "\" " + args);
    if (!CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, cwd, ref si, out pi)) { int e = Marshal.GetLastWin32Error(); CloseDesktop(d); return "CreateProcess failed " + e; }
    uint w = WaitForSingleObject(pi.hProcess, (uint)(seconds * 1000));
    string r;
    if (w == 0) { uint code; GetExitCodeProcess(pi.hProcess, out code); r = "exited by itself, code " + code; }
    else { TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 5000); r = "stopped after " + seconds + " s"; }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseDesktop(d);
    return "pid " + pi.dwProcessId + ": " + r;
  }
}
'@
$env:TU3_TRACE_NO_PAD = '1'
$env:TU3_TRACE_USER_DATA = $UserData
$env:SDL_AUDIO_DRIVER = 'dummy'
$env:SDL_AUDIODRIVER = 'dummy'
$line = "--headless=true --audio_mute=true --input_backend=xinput --user_data_root=`"$UserData`" $Extra"
"args: $line"
[HiddenRun]::Run((Join-Path $Folder 'skate3.exe'), $line, $Folder, 'tu3modtest', $Seconds)
