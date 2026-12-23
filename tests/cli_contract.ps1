# Copyright (c) 2026 Sapporo_ningyo
# Licensed under Apache License 2.0; see LICENSE and NOTICE.

#Requires -Version 5.1
param(
    [Parameter(Mandatory = $true)]
    [string] $Executable
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$launcher = (Get-Item -LiteralPath $Executable).FullName
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$utf8Bom = [Text.UTF8Encoding]::new($true, $true)
$cp932 = [Text.Encoding]::GetEncoding(932)
$snow = [char]0x96EA
$tab = [char]9
$lf = [string][char]10
$crlf = [string][char]13 + $lf

function Quote-Argument([string] $Value) {
    '"' + ($Value -creplace '(\\*)"', '$1$1\"' -creplace '(\\+)$', '$1$1') + '"'
}

function Start-CliProcess([string] $Program, [string[]] $Arguments, [string] $Directory) {
    $commandLine = ($Arguments | ForEach-Object { Quote-Argument $_ }) -join ' '
    $startup = [Diagnostics.ProcessStartInfo]::new($Program, $commandLine)
    $startup.UseShellExecute = $false
    $startup.CreateNoWindow = $true
    $startup.WorkingDirectory = $Directory
    $startup.RedirectStandardInput = $true
    $startup.RedirectStandardOutput = $true
    $startup.RedirectStandardError = $true
    $startup.StandardOutputEncoding = $utf8
    $startup.StandardErrorEncoding = $utf8
    [Diagnostics.Process]::Start($startup)
}

function Send-Commands($Process, [string[]] $Lines) {
    $bytes = $utf8.GetBytes(($Lines -join $lf) + $lf)
    $stream = $Process.StandardInput.BaseStream
    $stream.Write($bytes, 0, $bytes.Length)
    $stream.Flush()
}

function Receive-CliResult($Process, $OutputTask, $ErrorTask, [int] $Status, [string] $Description) {
    $tasks = [Threading.Tasks.Task[]]@($OutputTask, $ErrorTask)
    if (!$Process.WaitForExit(60000) -or ![Threading.Tasks.Task]::WaitAll($tasks, 5000)) {
        throw "CLI timeout while running $Description"
    }
    $stdout = $OutputTask.Result
    $stderr = $ErrorTask.Result
    if ($Process.ExitCode -ne $Status) {
        throw "$Description exited with $($Process.ExitCode), expected $Status.$lf$stdout$stderr"
    }
    [pscustomobject]@{ Out = $stdout; Err = $stderr }
}

function Close-CliProcess($Process) {
    try {
        if (!$Process.HasExited) {
            & "$env:SystemRoot\System32\taskkill.exe" /PID $Process.Id /T /F | Out-Null
            [void]$Process.WaitForExit(5000)
        }
    } finally {
        $Process.Dispose()
    }
}

function Invoke-Cli {
    param(
        [string[]] $Arguments = @(),
        [string[]] $Commands = @(),
        [int] $Status = 0,
        [string] $Directory = $PSScriptRoot,
        [string] $Program = $launcher
    )
    $process = Start-CliProcess $Program $Arguments $Directory
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if ($Commands.Count) { Send-Commands $process $Commands }
        $process.StandardInput.Close()
        $description = "'$Program' " + ($Arguments -join ' ')
        if ($Commands.Count) { $description += " with input '$($Commands -join ' | ')'" }
        Receive-CliResult $process $stdout $stderr $Status $description
    } finally {
        Close-CliProcess $process
    }
}

function Assert-Equal($Actual, $Expected, [string] $Context) {
    if ($Actual -cne $Expected) { throw "$Context expected <$Expected>, got <$Actual>" }
}

function Assert-Contains([string] $Text, [string] $Expected) {
    if (!$Text.Contains($Expected)) { throw "Expected '$Expected' in output:$lf$Text" }
}

function Assert-FileBytes([string] $Path, [byte[]] $Expected) {
    if (![Collections.StructuralComparisons]::StructuralEqualityComparer.Equals(
            [IO.File]::ReadAllBytes($Path), $Expected)) {
        throw "Unexpected file bytes in $Path"
    }
}

function Get-FixtureBytes([string[]] $Lines, [Text.Encoding] $Encoding) {
    ,([byte[]]($Encoding.GetPreamble() + $Encoding.GetBytes(($Lines -join $crlf) + $crlf)))
}

function Write-Fixture([string] $Path, [string[]] $Lines, [Text.Encoding] $Encoding = $utf8) {
    [IO.File]::WriteAllBytes($Path, (Get-FixtureBytes $Lines $Encoding))
}

function Write-WaveFixture([string] $Path) {
    $writer = [IO.BinaryWriter]::new([IO.File]::Create($Path))
    try {
        $ascii = [Text.Encoding]::ASCII
        $samples = [byte[]]::new(64)
        $writer.Write($ascii.GetBytes('RIFF'))
        $writer.Write([int](36 + $samples.Length))
        $writer.Write($ascii.GetBytes('WAVEfmt '))
        $writer.Write([int]16)
        $writer.Write([int16]1)
        $writer.Write([int16]1)
        $writer.Write([int]8000)
        $writer.Write([int]16000)
        $writer.Write([int16]2)
        $writer.Write([int16]16)
        $writer.Write($ascii.GetBytes('data'))
        $writer.Write($samples.Length)
        $writer.Write($samples)
    } finally {
        $writer.Dispose()
    }
}

function Find-RowId([string] $Listing, [string] $Key) {
    foreach ($line in ($Listing -split '\r?\n' | Select-Object -Skip 1)) {
        $cells = $line.Split($tab)
        if ($cells.Length -gt 1 -and $cells[1] -ceq $Key) { return $cells[0] }
    }
    throw "Missing row '$Key' in listing:$lf$Listing"
}

function Test-ExternalConflict($Entry, $Edit, $Marker, $Path, $Save) {
    $process = Start-CliProcess $launcher @('--input', $Entry) $PSScriptRoot
    try {
        $stderr = $process.StandardError.ReadToEndAsync()
        Send-Commands $process @($Edit)
        $timer = [Diagnostics.Stopwatch]::StartNew()
        do {
            $nextLine = $process.StandardOutput.ReadLineAsync()
            $remainingMs = [Math]::Max(0, 20000 - [int]$timer.ElapsedMilliseconds)
            if (!$nextLine.Wait($remainingMs) -or $null -eq $nextLine.Result) {
                throw "CLI did not report '$Marker' for '$Edit'"
            }
        } until ($nextLine.Result.Contains($Marker))
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $outside = [byte[]]([IO.File]::ReadAllBytes($Path) + $utf8.GetBytes("# external edit$crlf"))
        [IO.File]::WriteAllBytes($Path, $outside)
        Send-Commands $process @($Save)
        $process.StandardInput.Close()
        $result = Receive-CliResult $process $stdout $stderr 1 $Save
        Assert-Contains $result.Err 'changed'
        Assert-FileBytes $Path $outside
    } finally {
        Close-CliProcess $process
    }
}

function Test-Launcher([string] $FixtureRoot) {
    $help = Invoke-Cli @('--help')
    Assert-Contains $help.Out 'kme-cli.exe [OPTIONS]'
    Assert-Contains $help.Out 'element'
    Assert-Equal $help.Err '' 'One-shot help stderr'
    Assert-Equal ($help.Out.Contains('KoMapEdit v')) $false 'One-shot help banner'

    $session = Invoke-Cli -Commands @('--help', 'exit')
    Assert-Equal $session.Out $help.Out 'Redirected session stdout'
    Assert-Equal $session.Err '' 'Redirected session stderr'
    $invalid = Invoke-Cli @('unknown-command', '--help') -Status 2
    Assert-Contains $invalid.Err 'unknown-command'
    $stopped = Invoke-Cli -Commands @('unknown-command', '--help') -Status 2
    Assert-Equal $stopped.Out '' 'Redirected session stops on command error'
    Assert-Contains $stopped.Err 'unknown-command'

    $isolated = Join-Path $FixtureRoot 'launcher without main'
    [void][IO.Directory]::CreateDirectory($isolated)
    $onlyLauncher = Join-Path $isolated 'kme-cli.exe'
    Copy-Item -LiteralPath $launcher -Destination $onlyLauncher
    $missing = Invoke-Cli @('--help') -Program $onlyLauncher -Status 1
    Assert-Equal $missing.Out '' 'Launcher failure stdout'
    Assert-Contains $missing.Err 'Cannot start komapedit.exe beside kme-cli.exe'
}

function Test-Map([string] $Root) {
    $name = "main route $snow.txt"
    $source = Join-Path $Root $name
    $part = Join-Path $Root 'part.txt'
    $map = @(
        'BveTs Map 2.02:utf-8', '0;',
        "Station.Load('stations.csv');", "Structure.Load('structures.csv');",
        "Signal.Load('signals.csv');", "Sound.Load('sounds.csv');", "Sound3D.Load('sound3d.csv');",
        '$limit=90;', 'Section.SetSpeedLimit(0,50,$limit,null);', "include 'part.txt';", '300;'
    )
    Write-Fixture $source $map $utf8Bom
    $include = @('BveTs Map 2.02:shift_jis', '25;', "DrawDistance.Change(1000); # $snow")
    Write-Fixture $part $include $cp932
    $resources = [ordered]@{
        station = @{
            File = 'stations.csv'
            Lines = @('BveTs Station List 2.00:utf-8', 'sta,Station,10:00,10:01,10,0,0,0,0,,,0,0')
            Fields = @('stationKey=added', 'stationName=Added', 'arrivalTime=10:02', 'depertureTime=10:03',
                       'stoppageTime=30', 'defaultTime=', 'signalFlag=0', 'alightingTime=0', 'passengers=0',
                       'arrivalSoundKey=', 'depertureSoundKey=', 'doorReopen=0', 'stuckInDoor=0')
        }
        structure = @{
            File = 'structures.csv'
            Lines = @('BveTs Structure List 2.00:utf-8', 'pole,model.x')
            Fields = @('structureKey=added', 'filePath=model.x')
        }
        signal = @{
            File = 'signals.csv'
            Lines = @('BveTs Signal Aspects List 2.00:utf-8', 'aspect,pole', ',pole')
            Fields = @('signalAspectKey=added', 'mainStructureKeyCount=1', 'glareStructureKeyCount=1',
                       'structureKey1=pole', 'structureKey2=pole', 'glareComment1=Glare')
        }
        sound = @{
            File = 'sounds.csv'
            Lines = @('BveTs Sound List 2.00:utf-8', 'sound,short.wav')
            Fields = @('soundKey=added', 'filePath=short.wav', 'bufferCount=')
        }
        sound3d = @{
            File = 'sound3d.csv'
            Lines = @('BveTs Sound List 2.00:utf-8', 'ambient,short.wav')
            Fields = @('soundKey=added', 'filePath=short.wav', 'bufferCount=2')
        }
    }
    foreach ($list in $resources.Values) {
        Write-Fixture (Join-Path $Root $list.File) $list.Lines
    }
    $modelFixture = Join-Path $PSScriptRoot 'map_error_assets\texture-errors.x'
    Copy-Item -LiteralPath $modelFixture -Destination (Join-Path $Root 'model.x')
    Write-WaveFixture (Join-Path $Root 'short.wav')

    $prefix = @('--input', $source)
    $original = [IO.File]::ReadAllBytes($source)
    $listing = Invoke-Cli @('--input', $name, 'element', 'list', '--kind', 'section.speedLimit') -Directory $Root
    $limit = Find-RowId $listing.Out 'section.speedLimit'
    Assert-Contains (Invoke-Cli ($prefix + @('element', 'show', $limit))).Out 'null'
    $update = "element set $limit --field values.1=55"
    $session = Invoke-Cli $prefix @($update, ('source show "{0}"' -f $name), 'revert map', 'map info', 'exit')
    Assert-Contains $session.Out 'Section.SetSpeedLimit(0,55,$limit,null)'
    Assert-Contains $session.Out "dirty$($tab)0"
    Assert-FileBytes $source $original
    $preview = Invoke-Cli ($prefix + ($update -split ' '))
    Assert-Contains $preview.Out "validated$tab"
    Assert-FileBytes $source $original

    $listing = Invoke-Cli ($prefix + @('element', 'list', '--kind', 'drawDistance.change'))
    $partId = Find-RowId $listing.Out 'drawDistance.change'
    $batch = Join-Path $Root 'group edits.txt'
    Write-Fixture $batch @($update, "element set $partId --field value=950") $utf8Bom
    [void](Invoke-Cli ($prefix + @('edit', 'batch', $batch, '--save')))
    $expectedMap = Get-FixtureBytes ($map.Replace('0,50,$limit,null', '0,55,$limit,null')) $utf8Bom
    $expectedPart = Get-FixtureBytes ($include.Replace('Change(1000)', 'Change(950)')) $cp932
    Assert-FileBytes $source $expectedMap
    Assert-FileBytes $part $expectedPart
    Write-Fixture $batch @("element set $limit --field values.1=54", "element set $partId --field value=bad")
    $rejected = Invoke-Cli ($prefix + @('edit', 'batch', $batch, '--save')) -Status 1
    Assert-Equal ([string]::IsNullOrEmpty($rejected.Err)) $false 'Invalid batch diagnostic'
    Assert-FileBytes $source $expectedMap
    Assert-FileBytes $part $expectedPart

    $add = @('element', 'add', 'beacon.put', '--field', 'distance=50', '--field', 'type=1',
             '--field', 'section=0', '--field', 'sendData=7', '--save')
    [void](Invoke-Cli ($prefix + $add))
    $listing = Invoke-Cli ($prefix + @('element', 'list', '--kind', 'beacon.put'))
    $beacon = Find-RowId $listing.Out 'beacon.put'
    [void](Invoke-Cli ($prefix + @('element', 'delete', $beacon, '--save')))
    Assert-Equal ([IO.File]::ReadAllText($source, $utf8).Contains('Beacon.Put(')) $false 'Deleted Beacon'

    Write-Fixture $batch @(
        ('element add repeater --pair linked --field distance=175 --field method=Begin0 ' +
         '--field repeaterKey=linked --field trackKey=0 --field tilt=0 --field span=0 ' +
         '--field interval=5 --field structureKeys.count=1 --field structureKeys.0=pole'),
        'element add repeater --pair linked --field distance=225 --field method=End --field repeaterKey=linked',
        ('element add legacyFog.change --field distance=175 --field start=0 --field end=600 ' +
         '--field red=128 --field green=128 --field blue=128'),
        ('element add structure.put --field distance=175 --field structureKey=pole --field trackKey=0 ' +
         '--field x=1 --field y=0 --field z=0 --field rx=0 --field ry=0 --field rz=0 --field tilt=0 --field span=0')
    )
    [void](Invoke-Cli ($prefix + @('edit', 'batch', $batch, '--save')))
    $saved = [IO.File]::ReadAllBytes($source)
    $text = $utf8.GetString($saved)
    $begin = $text.IndexOf("Repeater['linked'].Begin0(", [StringComparison]::Ordinal)
    $end = $text.IndexOf("Repeater['linked'].End();", [StringComparison]::Ordinal)
    Assert-Equal ($begin -ge 0 -and $end -gt $begin) $true 'Repeater pair order'
    Assert-Contains $text 'Legacy.Fog(0,600,128,128,128);'
    $listing = Invoke-Cli ($prefix + @('element', 'list', '--kind', 'structure.put'))
    $placement = Find-RowId $listing.Out 'structure.put'
    $compact = $prefix + @('element', 'set', $placement, '--field', 'method=Put0', '--save')
    $refused = Invoke-Cli $compact -Status 1
    Assert-Contains $refused.Err '--confirm-offset-loss'
    Assert-FileBytes $source $saved
    [void](Invoke-Cli ($compact + '--confirm-offset-loss'))
    Assert-Contains ([IO.File]::ReadAllText($source, $utf8)) "Structure['pole'].Put0("

    foreach ($family in $resources.Keys) {
        $list = $resources[$family]
        $path = Join-Path $Root $list.File
        $add = @('resource', 'add', $family, '--save')
        foreach ($field in $list.Fields) { $add += @('--field', $field) }
        [void](Invoke-Cli ($prefix + $add))
        $listing = Invoke-Cli ($prefix + @('resource', 'list', $family))
        $editId = Find-RowId $listing.Out 'added'
        $saved = [IO.File]::ReadAllBytes($path)
        $show = "resource show $family $editId"
        $preview = Invoke-Cli $prefix @(
            "resource set $family $editId --field comment=Pending", $show, 'revert map', $show, 'exit'
        )
        Assert-Equal ([regex]::Matches($preview.Out, "$($tab)Pending$tab").Count) 1 "$family draft comment"
        Assert-FileBytes $path $saved
        $set = @('resource', 'set', $family, $editId, '--field', "comment=CLI $snow", '--save')
        [void](Invoke-Cli ($prefix + $set))
        $resource = Invoke-Cli ($prefix + @('resource', 'show', $family, $editId))
        Assert-Contains $resource.Out "CLI $snow"
        if ($family -eq 'signal') { Assert-Contains $resource.Out "glareComment1$($tab)Glare" }
        [void](Invoke-Cli ($prefix + @('resource', 'delete', $family, $editId, '--save')))
        Assert-Equal ([IO.File]::ReadAllText($path, $utf8).Contains('added')) $false "$family deleted row"
    }

    Test-ExternalConflict $source "element set $limit --field values.1=60" "applied$tab" $source 'save map'
    $source
}

function Test-OrphanTransitions([string] $Root) {
    $source = Join-Path $Root 'transitions.txt'
    Write-Fixture $source @(
        'BveTs Map 2.02:utf-8', '0;', 'Curve.BeginTransition();', 'Gradient.BeginTransition();',
        '100;', 'Curve.Begin(450,0.1);', 'Gradient.Begin(10);',
        '200;', 'Curve.BeginTransition();', 'Gradient.BeginTransition();', '300;'
    )
    $original = [IO.File]::ReadAllBytes($source)
    $prefix = @('--input', $source, 'element')
    foreach ($family in @('curve', 'gradient')) {
        $listing = Invoke-Cli ($prefix + @('list', '--kind', $family))
        $ids = @($listing.Out -split '\r?\n' | Where-Object { $_.Contains('BeginTransition()') } |
            ForEach-Object { $_.Split($tab)[0] })
        Assert-Equal $ids.Count 2 "$family transition count"
        [void](Invoke-Cli ($prefix + @('set', $ids[0], '--field', 'distance=15')))
        $refused = Invoke-Cli ($prefix + @('set', $ids[1], '--field', 'distance=215', '--save')) -Status 1
        Assert-Contains $refused.Err 'unpaired BeginTransition is read-only'
        Assert-FileBytes $source $original
    }
}

function Test-OtherTrain([string] $Root) {
    $entry = Join-Path $Root 'other-train route.txt'
    $events = Join-Path $Root 'train-events.txt'
    Write-Fixture (Join-Path $Root 'train.txt') @('BveTs Train 1.01:utf-8')
    Write-Fixture $entry @(
        'BveTs Map 2.02:utf-8',
        '0; Curve.SetGauge(1.067);',
        'Train[''reverse''].Load(''train.txt'',''0'',-1);',
        'Train.Add(''clock'', ''train.txt'', ''0'', 1);',
        'Train[''seconds''].Load(''train.txt'',''0'',1);',
        'include ''train-events.txt'';',
        '500;'
    )
    Write-Fixture $events @(
        'BveTs Map 2.02:utf-8',
        '100; Train[''reverse''].Enable(''8:13:30'');',
        '200; Train[''reverse''].Stop(2,60,2,70);',
        '300;'
    ) $utf8Bom
    $entryBytes = [IO.File]::ReadAllBytes($entry)
    $original = [IO.File]::ReadAllBytes($events)
    $prefix = @('--input', $entry)
    $kinds = Invoke-Cli @('element', 'kinds')
    Assert-Contains $kinds.Out 'otherTrain.enable'
    Assert-Contains $kinds.Out 'otherTrain.stop'
    $enable = Find-RowId (Invoke-Cli ($prefix + @('element', 'list', '--kind', 'otherTrain.enable'))).Out 'otherTrain.enable'
    $stop = Find-RowId (Invoke-Cli ($prefix + @('element', 'list', '--kind', 'otherTrain.stop'))).Out 'otherTrain.stop'
    Assert-Contains (Invoke-Cli ($prefix + @('element', 'show', $enable))).Out "Enable('8:13:30')"
    $setTime = "element set $enable --field time=29611.5"
    $setStop = "element set $stop --field stopTime=61"
    $clock = 'element add otherTrain.enable --target-file train-events.txt --field distance=200 --field trainKey=clock --field time=9:30:00'
    $seconds = 'element add otherTrain.enable --target-file train-events.txt --field distance=200 --field trainKey=seconds --field time=950.25'
    $addStop = 'element add otherTrain.stop --target-file train-events.txt --field distance=200 --field trainKey=clock --field decelerate=2 --field stopTime=0 --field accelerate=1.5 --field speed=45'
    $showSource = 'source show train-events.txt'
    $preview = Invoke-Cli $prefix @($setTime, $setStop, $clock, $seconds, $addStop,
        $showSource, 'revert map', $showSource, 'exit')
    Assert-Contains $preview.Out "Train['reverse'].Enable(29611.5);"
    Assert-Contains $preview.Out "Train['reverse'].Stop(2,61,2,70);"
    Assert-Contains $preview.Out "Train['clock'].Enable('09:30:00');"
    Assert-Contains $preview.Out "Train['seconds'].Enable(950.25);"
    Assert-Contains $preview.Out "Train['clock'].Stop(2,0,1.5,45);"
    Assert-Contains $preview.Out "Train['reverse'].Enable('8:13:30');"
    Assert-FileBytes $events $original

    $duplicate = Invoke-Cli ($prefix + @('element', 'add', 'otherTrain.enable',
        '--target-file', $events, '--field', 'distance=200', '--field', 'trainKey=REVERSE',
        '--field', 'time=0')) -Status 1
    Assert-Contains $duplicate.Err 'Duplicate Train[reverse].Enable'
    Assert-Contains $duplicate.Err 'train-events.txt'
    $unknown = Invoke-Cli $prefix @($addStop.Replace('trainKey=clock', 'trainKey=unknown')) -Status 1
    Assert-Contains $unknown.Err "Unknown trainKey 'unknown'"
    $keyChange = Invoke-Cli ($prefix + @('element', 'set', $stop, '--field', 'trainKey=clock')) -Status 1
    Assert-Contains $keyChange.Err 'unsupported semantic edit field trainKey'
    foreach ($invalid in @("element set $enable --field time=9:60:00",
                           "element set $stop --field speed=NaN",
                           $addStop.Replace(' --field speed=45', ''))) {
        [void](Invoke-Cli $prefix @($invalid) -Status 1)
    }
    Assert-FileBytes $events $original
    $saved = Invoke-Cli $prefix @($setTime, $setStop, $clock, $seconds, $addStop,
        'save map', 'reload', $showSource, 'exit')
    Assert-Contains $saved.Out "Train['clock'].Enable('09:30:00');"
    Assert-Contains $saved.Out "Train['seconds'].Enable(950.25);"
    Assert-Contains $saved.Out "Train['clock'].Stop(2,0,1.5,45);"
    Assert-Contains (Invoke-Cli ($prefix + @('element', 'list', '--kind', 'otherTrain.stop'))).Out "Train['reverse'].Stop(2,61,2,70);"
    Assert-FileBytes $entry $entryBytes
}

function Test-Scenario([string] $Root, [string] $Source) {
    foreach ($name in @('second.txt', 'third.txt')) {
        Write-Fixture (Join-Path $Root $name) @('BveTs Map 2.02:utf-8', '100;', '200;')
    }
    $scenario = Join-Path $Root "service $snow.txt"
    Write-Fixture $scenario @(
        'BveTs Scenario 2.00:utf-8', 'Title = Test',
        "Route = $([IO.Path]::GetFileName($Source)) * 2 | second.txt", 'Vehicle = first.txt', '# trailing'
    )
    $prefix = @('--input', $scenario)
    $list = @('scenario', 'candidate', 'list', 'route')
    Assert-Contains (Invoke-Cli ($prefix + $list)).Out "second.txt$($tab)1$($tab)0$($tab)0"
    $selected = $prefix + @('--route-index', '0')
    $original = [IO.File]::ReadAllBytes($scenario)
    $title = 'A "quoted" path\'
    $quoted = Invoke-Cli ($selected + @('scenario', 'set', '--field', "Title=$title"))
    Assert-Contains $quoted.Out ("Title$tab" + $title.Replace('\', '\\'))
    Assert-FileBytes $scenario $original

    $listing = Invoke-Cli ($selected + @('element', 'list', '--kind', 'section.speedLimit'))
    $limit = Find-RowId $listing.Out 'section.speedLimit'
    $blocked = Invoke-Cli $selected @(
        "element set $limit --field values.1=61", 'scenario candidate set route 0 --path second.txt', 'save scenario'
    ) -Status 1
    Assert-Contains $blocked.Err 'Save or revert the active Map'
    Assert-FileBytes $scenario $original
    $active = Invoke-Cli $selected @(
        'scenario set --field Title=Preview', 'revert scenario',
        'scenario candidate set route 0 --path third.txt --implicit-weight', 'save scenario', 'map info', 'exit'
    )
    Assert-Contains $active.Out "route_reloaded$tab"
    Assert-Contains $active.Out 'third.txt'
    Assert-Contains ([IO.File]::ReadAllText($scenario, $utf8)) "Title = Test$($crlf)Route = third.txt | second.txt"

    $commands = @('scenario set --field Title=Pending', 'scenario select 1')
    $refused = Invoke-Cli $selected $commands -Status 1
    Assert-Contains $refused.Err '--discard'
    $switched = Invoke-Cli $selected @($commands[0], "$($commands[1]) --discard", 'scenario show', 'exit')
    Assert-Contains $switched.Out "Title$($tab)Test"
    Assert-Contains $switched.Out "second.txt$($tab)1$($tab)0$($tab)1"
    $insert = @('scenario', 'candidate', 'add', 'vehicle', '--path', 'new vehicle.txt',
                '--weight', '3', '--before', '0', '--save')
    [void](Invoke-Cli ($prefix + $insert))
    Assert-Contains ([IO.File]::ReadAllText($scenario, $utf8)) 'Vehicle = new vehicle.txt * 3 | first.txt'
    foreach ($index in 1..2) {
        [void](Invoke-Cli ($prefix + @('scenario', 'candidate', 'delete', 'vehicle', '0', '--save')))
    }
    Assert-Contains ([IO.File]::ReadAllText($scenario, $utf8)) "Vehicle = $crlf"
    $missingRoute = @('scenario', 'candidate', 'set', 'route', '0', '--path', 'missing.txt', '--save')
    $failed = Invoke-Cli ($selected + $missingRoute) -Status 1
    Assert-Contains $failed.Out "saved$tab"
    Assert-Contains $failed.Err 'Scenario saved. Route reload failed'
    Assert-Contains ([IO.File]::ReadAllText($scenario, $utf8)) 'Route = missing.txt | second.txt'
    $removed = Invoke-Cli ($prefix + @('--route-index', '1')) @(
        'scenario candidate delete route 1', 'save scenario', 'scenario candidate list route', 'map info'
    ) -Status 1
    Assert-Contains $removed.Out "missing.txt$($tab)1$($tab)0$($tab)0"
    Assert-Contains $removed.Err 'select a Scenario Route'
    $last = Invoke-Cli ($prefix + @('scenario', 'candidate', 'delete', 'route', '0', '--save')) -Status 1
    Assert-Contains $last.Err 'Keep at least one Route candidate'
    Test-ExternalConflict $scenario 'scenario set --field Title=Conflict' "Title$($tab)Conflict" $scenario 'save scenario'
}

$tempDir = (Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName
$fixtureRoot = Join-Path $tempDir ('komapedit-cli-' + [Guid]::NewGuid().ToString('N'))
$fixture = [IO.Directory]::CreateDirectory($fixtureRoot)
try {
    Test-Launcher $fixture.FullName
    $root = [IO.Directory]::CreateDirectory((Join-Path $fixture.FullName "$snow routes and lists")).FullName
    $source = Test-Map $root
    Test-OrphanTransitions $root
    Test-OtherTrain $root
    Test-Scenario $root $source
} finally {
    $resolved = Get-Item -LiteralPath $fixtureRoot
    if ($resolved.FullName -ne $fixtureRoot -or ($resolved.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected CLI fixture directory: $fixtureRoot"
    }
    Remove-Item -LiteralPath $resolved.FullName -Recurse -Force
}

Write-Output "CLI working-copy contract passed for $launcher"
