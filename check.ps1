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
$rows = @($all | Where-Object { $_.Current.AutomationId -in 'DualClock.SG','DualClock.RU','DualClock.Date' })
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
if ($rows.Count -ne 3) { throw "Expected three rows, found $($rows.Count)." }
$now = [datetime]::UtcNow
$zones = @{'DualClock.SG'='Singapore Standard Time'; 'DualClock.RU'='Russian Standard Time'; 'DualClock.Date'='Singapore Standard Time'}
$culture = [Globalization.CultureInfo]::GetCultureInfo('ru-RU')
function ExpectedLabel($time, $id) {
    if ($id -ne 'DualClock.Date') { return $time.ToString('HH\:mm') }
    $day = $culture.DateTimeFormat.GetAbbreviatedDayName($time.DayOfWeek)
    return $time.ToString('dd\.MM ') + $culture.TextInfo.ToTitleCase($day)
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
if ($rects.Count -ne 3 -or $rects['DualClock.SG'].Bottom -gt $rects['DualClock.RU'].Top -or
    $rects['DualClock.RU'].Bottom -gt $rects['DualClock.Date'].Top) {
    throw 'Rows missing, overlapping or reversed.'
}
