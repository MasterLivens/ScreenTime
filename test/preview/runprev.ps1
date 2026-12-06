# 启动界面预览壳（AWTK/SDL 的 DLL 走 PATH，和 run.ps1 一样）
# 用法: runprev.ps1 [parent|settings|advanced|presets|models|warn|lock]
param([string]$Arg = '')
$b = 'D:\Work\ScreenTime\out\awtk_gl'
$env:PATH = "$b;$b\third_party\SDL2;$env:PATH"
if ($Arg) {
  Start-Process -FilePath 'D:\Work\ScreenTime\tools\uipreview.exe' -WorkingDirectory 'D:\Work\ScreenTime' -ArgumentList $Arg
} else {
  Start-Process -FilePath 'D:\Work\ScreenTime\tools\uipreview.exe' -WorkingDirectory 'D:\Work\ScreenTime'
}
Start-Sleep -Seconds 3
Get-Process uipreview -ErrorAction SilentlyContinue | ForEach-Object { "pid=$($_.Id)" }
