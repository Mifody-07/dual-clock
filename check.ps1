# Read the rendered controls, not just the process state. Does not click the taskbar.
param([switch]$Restored)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$a = [System.Windows.Automation.AutomationElement]
$condition = [System.Windows.Automation.PropertyCondition]::new($a::ClassNameProperty, 'Shell_TrayWnd')
$bar = $a::RootElement.FindFirst([System.Windows.Automation.TreeScope]::Children, $condition)
if (!$bar) { throw 'Primary taskbar not found.' }
$bounds = $bar.Current.BoundingRectangle
if ($bounds.Width -ge $bounds.Height) { throw 'The primary taskbar is not vertical.' }
$scope = [System.Windows.Automation.TreeScope]::Descendants
$all = $bar.FindAll($scope, [System.Windows.Automation.Condition]::TrueCondition)
$rows = @($all | Where-Object { $_.Current.AutomationId -like 'DualClock.*' -and !$_.Current.IsOffscreen })
if ($Restored) {
    if ($rows.Count) { throw 'DualClock is still visible.' }
    $walker = [System.Windows.Automation.TreeWalker]::RawViewWalker
    $stock = foreach ($button in $all) {
        if ($button.Current.AutomationId -ne 'SystemTrayIcon') { continue }
        $child = $walker.GetFirstChild($button)
        while ($child) {
            if ($child.Current.AutomationId -eq 'TimeInnerTextBlock') { $child; break }
            $child = $walker.GetNextSibling($child)
        }
    }
    if (!$stock -or $stock.Current.BoundingRectangle.IsEmpty) { throw 'Original time not found.' }
    "Original clock: $($stock.Current.Name)"
    return
}
$file = "$env:LOCALAPPDATA\DualClock\settings.json"
$cfg = if (Test-Path -LiteralPath $file) { Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json }
else { @{firstZone='Singapore Standard Time'; secondZone='Russian Standard Time'; showDate=$true; showWeekday=$true} }
$expectedRows = 2 + [int]($cfg.showDate -or $cfg.showWeekday)
if ($rows.Count -ne $expectedRows) { throw "Expected $expectedRows rows, found $($rows.Count)." }
$now = [datetime]::UtcNow
$dateZone = if ($cfg.dateFromSecond) { $cfg.secondZone } else { $cfg.firstZone }
$zones = @{'DualClock.First'=$cfg.firstZone; 'DualClock.Second'=$cfg.secondZone; 'DualClock.Date'=$dateZone}
$culture = [Globalization.CultureInfo]::GetCultureInfo('ru-RU')
function ExpectedLabel($time, $id) {
    if ($id -ne 'DualClock.Date') { return $time.ToString('HH\:mm') }
    $day = $culture.DateTimeFormat.GetAbbreviatedDayName($time.DayOfWeek)
    $parts = @()
    if ($cfg.showDate) { $parts += $time.ToString('dd\.MM') }
    if ($cfg.showWeekday) { $parts += $culture.TextInfo.ToTitleCase($day) }
    return $parts -join ' '
}
$rects = @{}
foreach ($row in $rows) {
    $c = $row.Current
    $r = $c.BoundingRectangle
    $time = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId($now, $zones[$c.AutomationId])
    $expected = ExpectedLabel $time $c.AutomationId
    if ($time.Second -lt 2 -and !$c.Name.EndsWith($expected)) {
        $expected = ExpectedLabel ($time.AddMinutes(-1)) $c.AutomationId
    }
    if (!$c.Name.EndsWith($expected) -or $r.IsEmpty -or !$bounds.Contains($r)) {
        throw "Unexpected row $($c.AutomationId): $($c.Name) at $r, expected $expected."
    }
    $rects[$c.AutomationId] = $r
    "$($c.AutomationId) $expected at $r"
}
if ($rects.Count -ne $expectedRows -or $rects['DualClock.First'].Bottom -gt $rects['DualClock.Second'].Top -or
    ($expectedRows -eq 3 -and $rects['DualClock.Second'].Bottom -gt $rects['DualClock.Date'].Top)) {
    throw 'Rows missing, overlapping or reversed.'
}
