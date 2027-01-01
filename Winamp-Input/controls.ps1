# Address only the new process's main window. No global hotkeys or DDE.
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class MfmTestWindow {
    private delegate bool EnumFunc(IntPtr hwnd, IntPtr arg);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumFunc f,IntPtr arg);
    [DllImport("user32.dll")] private static extern int GetWindowThreadProcessId(IntPtr hwnd, out int pid);
    [DllImport("user32.dll")] private static extern int GetClassName(IntPtr hwnd,StringBuilder s,int n);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern int GetWindowText(IntPtr hwnd,StringBuilder s,int n);
    [DllImport("user32.dll")] private static extern bool PostMessage(IntPtr hwnd,int msg,int w,int l);
    public static IntPtr Find(int id) {
        IntPtr found=IntPtr.Zero;
        EnumWindows((h,a)=>{
            int pid;
            GetWindowThreadProcessId(h,out pid);
            if (pid==id) {
                var text=new StringBuilder(256);
                GetClassName(h,text,256);
                if (text.ToString()=="XMPLAY-MAIN") found=h;
            }
            return true;
        },IntPtr.Zero);
        return found;
    }
    public static string Title(IntPtr h) {
        var text=new StringBuilder(256);
        GetWindowText(h,text,256);
        return text.ToString();
    }
    public static void Key(IntPtr h,int id,int key,int scan) {
        int pid;
        GetWindowThreadProcessId(h,out pid);
        if (pid!=id) throw new Exception("Window changed");
        PostMessage(h,0x100,key,(scan<<16)|1);
        PostMessage(h,0x101,key,(scan<<16)|unchecked((int)0xc0000001));
    }
    public static void Close(IntPtr h,int id) {
        int pid;
        GetWindowThreadProcessId(h,out pid);
        if (pid==id) PostMessage(h,0x10,0,0);
    }
}
'@
function Invoke-PlaybackControls($Process) {
    $id=$Process.Id
    for ($i=0;$i -lt 50;$i++) {
        Start-Sleep -Milliseconds 100
        $window=[MfmTestWindow]::Find($id)
        if ($window -ne [IntPtr]::Zero -and [MfmTestWindow]::Title($window) -like '*probe-*') { break }
    }
    Start-Sleep -Milliseconds 600
    foreach ($key in @(@(80,0x19),@(80,0x19),@(39,0x14d),@(37,0x14b),@(35,0x14f),@(35,0x14f))) {
        [MfmTestWindow]::Key($window,$id,$key[0],$key[1])
        Start-Sleep -Milliseconds 400
        Write-Output "key=$($key[0]) title=$([MfmTestWindow]::Title($window))"
    }
    $lines=@()
    try {
        do {
            $next=$Process.StandardError.ReadLineAsync()
            if (!$next.Wait(2000) -or $null -eq $next.Result) { throw 'Stop was not observed before close' }
            $lines+=$next.Result
            Write-Output $next.Result
        } until ($next.Result -eq 'in_mfm stop 1')
    } finally {
        [MfmTestWindow]::Close($window,$id)
    }
    $seeks=@($lines | Where-Object { $_ -match '^in_mfm flush ' } | ForEach-Object { [int]($_.Split(' ')[2]) })
    if ($seeks.Count -lt 2 -or $seeks[0] -le $seeks[1] -or
        !($lines -like 'in_mfm cancel *') -or !($lines -contains 'in_mfm nonzero 1')) {
        throw 'Expected two seeks and an interrupted stream'
    }
}
