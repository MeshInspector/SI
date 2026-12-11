$xs = @{}
$hFilesNumber = 0
$cppFilesNumber = 0
function MyCountLines
{
    param
    (
        $file
    )
    foreach($line in [System.IO.File]::ReadLines($file))
    {
        ++$xs[$line.Length]
    }
}

$sourcePath = "..\source\"

foreach($file in Get-ChildItem -Path $sourcePath -Recurse -Filter *.h)
{
    MyCountLines($file.FullName)
    ++$hFilesNumber
}

foreach($file in Get-ChildItem -Path $sourcePath -Recurse -Filter *.cpp)
{
    MyCountLines($file.FullName)
    ++$cppFilesNumber
}

$xs.GetEnumerator() | Sort-Object -Property key
Write-Output "hFilesNumber = " $hFilesNumber
Write-Output "cppFilesNumber = " $cppFilesNumber
