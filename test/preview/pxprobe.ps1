param([string]$In, [int]$X, [int]$Y, [int]$W, [int]$H)
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Bitmap]::new($In)
Write-Output ("image {0}x{1}" -f $src.Width, $src.Height)
$hist = @{}
for ($y = $Y; $y -lt [Math]::Min($Y+$H, $src.Height); $y += 3) {
  for ($x = $X; $x -lt [Math]::Min($X+$W, $src.Width); $x += 3) {
    $c = $src.GetPixel($x, $y)
    $k = "{0},{1},{2}" -f $c.R, $c.G, $c.B
    if ($hist.ContainsKey($k)) { $hist[$k]++ } else { $hist[$k] = 1 }
  }
}
$src.Dispose()
$hist.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 8 | ForEach-Object { "rgb({0}) x{1}" -f $_.Key, $_.Value }
