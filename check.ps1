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
$zones = @($cfg.firstZone,$cfg.secondZone)
$index = [int]$cfg.dateFromSecond
$style = 'HH:mm'
$format = 'dd.MM'
if ($cfg.clocks) {
    $zones = @($cfg.clocks.zone)
    $index = [int]$cfg.dateIndex
    $style = $cfg.timeFormat.Replace('ч','H').Replace('Ч','H').Replace('м','m').Replace('М','m').Replace('M','m').Replace('с','s').Replace('С','s')
    $format = $cfg.dateFormat.Replace('д','d').Replace('Д','d').Replace('м','M').Replace('М','M').Replace('m','M').Replace('г','y').Replace('Г','y')
}
$ids = @('First','Second','Third','Fourth')[0..($zones.Count-1)]
if ($cfg.showDate -or $cfg.showWeekday) { $ids += 'Date' }
if ($cfg.showDate -and $cfg.showWeekday -and $rows.Count -gt $ids.Count) { $ids += 'Weekday' }
if ($rows.Count -ne $ids.Count) { throw "Expected $($ids.Count) rows, found $($rows.Count)." }
$now = [datetime]::UtcNow
$culture = [Globalization.CultureInfo]::GetCultureInfo('ru-RU')
$en = [Globalization.CultureInfo]::GetCultureInfo('en-US')
function CalendarLabel($time) {
    $day = $culture.DateTimeFormat.GetAbbreviatedDayName($time.DayOfWeek)
    $day = switch -CaseSensitive ($cfg.weekdayFormat) {
        'ПН' { $day.ToUpperInvariant() }
        'пн' { $day.ToLowerInvariant() }
        'Mon' { $time.ToString('ddd',$en) }
        'MON' { $time.ToString('ddd',$en).ToUpperInvariant() }
        'Понедельник' { $culture.TextInfo.ToTitleCase($time.ToString('dddd',$culture)) }
        default { $culture.TextInfo.ToTitleCase($day) }
    }
    $parts = @()
    if ($cfg.showDate) {
        $month = @('янв','фев','мар','апр','май','июн','июл','авг','сен','окт','ноя','дек')[$time.Month-1]
        $parts += $time.ToString($format.Replace('MMM',"'$month'"),$en)
    }
    if ($cfg.showWeekday) { $parts += $day }
    return $parts -join ' '
}
$calendar = @()
$bottom = $bounds.Top
for ($i=0; $i -lt $rows.Count; $i++) {
    $c = $rows[$i].Current
    $r = $c.BoundingRectangle
    if ($c.AutomationId -ne "DualClock.$($ids[$i])" -or $r.IsEmpty -or !$bounds.Contains($r) -or $r.Top -lt $bottom) {
        throw "Unexpected row $($c.AutomationId) at $r."
    }
    $bottom = $r.Bottom
    if ($i -lt $zones.Count) {
        $time = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId($now,$zones[$i])
        if (!(0..2 | Where-Object { $c.Name.EndsWith($time.AddSeconds(-$_).ToString($style,$en)) } | Measure-Object).Count) {
            throw "Wrong time: $($c.Name), expected $($time.ToString($style,$en))"
        }
    } else { $calendar += $c.Name }
    "$($c.AutomationId) $($c.Name) at $r"
}
$date = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId($now,$zones[$index])
if (($calendar -join ' ') -cnotin @((CalendarLabel $date),(CalendarLabel ($date.AddSeconds(-2))))) {
    throw "Wrong calendar: $calendar"
}
