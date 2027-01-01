param(
    [Parameter(Mandatory = $true)][string]$RunDir,
    [string]$OutFile = ''
)

$ErrorActionPreference = 'Stop'
$Inv = [System.Globalization.CultureInfo]::InvariantCulture
$RunDir = (Resolve-Path -LiteralPath $RunDir).Path
if ([string]::IsNullOrWhiteSpace($OutFile)) { $OutFile = Join-Path $RunDir 'report.html' }

function Read-Jsonl([string]$path) {
    $list = New-Object System.Collections.ArrayList
    if (-not (Test-Path -LiteralPath $path)) { return $list }
    foreach ($line in [System.IO.File]::ReadAllLines($path, [System.Text.Encoding]::UTF8)) {
        if ([string]::IsNullOrWhiteSpace($line)) { continue }
        try { [void]$list.Add(($line | ConvertFrom-Json)) } catch { }
    }
    return $list
}

function To-Double($v, [double]$def = 0.0) {
    if ($null -eq $v) { return $def }
    $s = [string]$v
    if ($s.Length -eq 0) { return $def }
    $d = 0.0
    if ([double]::TryParse($s, [System.Globalization.NumberStyles]::Float, $Inv, [ref]$d)) { return $d }
    return $def
}

function Median([double[]]$values) {
    if ($null -eq $values -or $values.Length -eq 0) { return 0.0 }
    $arr = @($values | Where-Object { -not [double]::IsNaN($_) -and -not [double]::IsInfinity($_) } | Sort-Object)
    if ($arr.Count -eq 0) { return 0.0 }
    $mid = [int]($arr.Count / 2)
    if ($arr.Count % 2 -eq 1) { return [double]$arr[$mid] }
    return ([double]$arr[$mid - 1] + [double]$arr[$mid]) / 2.0
}

function Mean([double[]]$values) {
    if ($null -eq $values -or $values.Length -eq 0) { return 0.0 }
    $sum = 0.0; $n = 0
    foreach ($v in $values) { if (-not [double]::IsNaN($v)) { $sum += $v; $n++ } }
    if ($n -eq 0) { return 0.0 }
    return $sum / $n
}

function MaxOf([double[]]$values) {
    $m = 0.0
    foreach ($v in $values) { if ($v -gt $m) { $m = $v } }
    return $m
}

function MinOf([double[]]$values) {
    if ($null -eq $values -or $values.Length -eq 0) { return 0.0 }
    $m = [double]::MaxValue
    foreach ($v in $values) { if ($v -lt $m) { $m = $v } }
    return $m
}

function Esc-Html([string]$s) {
    if ($null -eq $s) { return '' }
    return $s.Replace('&', '&amp;').Replace('<', '&lt;').Replace('>', '&gt;').Replace('"', '&quot;')
}

function Fmt([double]$v, [int]$digits = 1) {
    if ([double]::IsNaN($v) -or [double]::IsInfinity($v)) { return '—' }
    return $v.ToString('F' + $digits, $Inv)
}

function New-SvgChart {
    param(
        [string]$Title,
        [array]$Series,
        [double]$YMin = [double]::NaN,
        [double]$YMax = [double]::NaN,
        [string]$Unit = ''
    )
    $W = 920; $H = 230; $L = 58; $R = 16; $T = 30; $B = 28
    $plotW = $W - $L - $R; $plotH = $H - $T - $B
    $count = 0
    foreach ($s in $Series) { if ($s.Values.Length -gt $count) { $count = $s.Values.Length } }
    if ($count -lt 2) { return '<div class="chart"><div class="chart-title">' + (Esc-Html $Title) + '</div><div class="muted">数据不足</div></div>' }
    if ([double]::IsNaN($YMin) -or [double]::IsNaN($YMax)) {
        $mn = [double]::MaxValue; $mx = -[double]::MaxValue
        foreach ($s in $Series) {
            foreach ($v in $s.Values) {
                if ([double]::IsNaN($v) -or [double]::IsInfinity($v)) { continue }
                if ($v -lt $mn) { $mn = $v }
                if ($v -gt $mx) { $mx = $v }
            }
        }
        if ($mn -eq [double]::MaxValue) { $mn = 0; $mx = 1 }
        if ([double]::IsNaN($YMin)) { $YMin = $mn }
        if ([double]::IsNaN($YMax)) { $YMax = $mx }
        if ($YMax -le $YMin) { $YMax = $YMin + 1 }
        $pad = ($YMax - $YMin) * 0.08
        if ([double]::IsNaN($YMin) -or $true) { }
        $YMin = $YMin - $pad
        $YMax = $YMax + $pad
        if ($YMin -lt 0 -and $mn -ge 0) { $YMin = 0 }
    }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('<div class="chart"><div class="chart-title">' + (Esc-Html $Title) + '</div>')
    [void]$sb.Append('<svg viewBox="0 0 ' + $W + ' ' + $H + '" preserveAspectRatio="none" class="svgchart">')
    [void]$sb.Append('<rect x="' + $L + '" y="' + $T + '" width="' + $plotW + '" height="' + $plotH + '" fill="#f8fafc" stroke="#e2e8f0"/>')
    for ($g = 0; $g -le 4; $g++) {
        $yy = $T + $plotH * $g / 4.0
        $val = $YMax - ($YMax - $YMin) * $g / 4.0
        [void]$sb.Append('<line x1="' + $L + '" y1="' + [math]::Round($yy, 1) + '" x2="' + ($L + $plotW) + '" y2="' + [math]::Round($yy, 1) + '" stroke="#e2e8f0" stroke-width="1"/>')
        [void]$sb.Append('<text x="' + ($L - 6) + '" y="' + [math]::Round($yy + 4, 1) + '" text-anchor="end" font-size="10" fill="#64748b">' + (Fmt $val 1) + '</text>')
    }
    $idx = 0
    foreach ($s in $Series) {
        $pts = New-Object System.Text.StringBuilder
        $n = $s.Values.Length
        $step = [math]::Max(1, [int][math]::Floor($n / 600))
        $first = $true
        for ($i = 0; $i -lt $n; $i += $step) {
            $v = [double]$s.Values[$i]
            if ([double]::IsNaN($v) -or [double]::IsInfinity($v)) { $first = $true; continue }
            if ($v -lt $YMin) { $v = $YMin }
            if ($v -gt $YMax) { $v = $YMax }
            $x = $L + $plotW * ($i / [double]($n - 1))
            $y = $T + $plotH * (1.0 - ($v - $YMin) / ($YMax - $YMin))
            if (-not $first) { [void]$pts.Append(' ') }
            [void]$pts.Append((Fmt $x 1) + ',' + (Fmt $y 1))
            $first = $false
        }
        if ($pts.Length -gt 0) {
            [void]$sb.Append('<polyline fill="none" stroke="' + $s.Color + '" stroke-width="1.4" points="' + $pts.ToString() + '"/>')
        }
        $lx = $L + 8 + $idx * 170
        [void]$sb.Append('<rect x="' + $lx + '" y="8" width="12" height="4" fill="' + $s.Color + '"/>')
        [void]$sb.Append('<text x="' + ($lx + 16) + '" y="14" font-size="11" fill="#334155">' + (Esc-Html $s.Name) + '</text>')
        $idx++
    }
    if ($Unit.Length -gt 0) {
        [void]$sb.Append('<text x="' + $L + '" y="' + ($H - 6) + '" font-size="10" fill="#64748b">' + (Esc-Html $Unit) + '</text>')
    }
    [void]$sb.Append('</svg></div>')
    return $sb.ToString()
}

$summaryPath = Join-Path $RunDir 'summary.json'
$metricsPath = Join-Path $RunDir 'metrics.csv'
$actionsPath = Join-Path $RunDir 'actions.jsonl'
$eventsPath = Join-Path $RunDir 'events.jsonl'
$summary = $null
if (Test-Path -LiteralPath $summaryPath) { $summary = Get-Content -Raw -LiteralPath $summaryPath -Encoding UTF8 | ConvertFrom-Json }
$actions = Read-Jsonl $actionsPath
$events = Read-Jsonl $eventsPath
$rows = @()
if (Test-Path -LiteralPath $metricsPath) { $rows = @(Import-Csv -LiteralPath $metricsPath) }
$n = $rows.Count

$aliveRows = @($rows | Where-Object { $_.wm_alive -eq '1' })
$allRows = $rows

function Col([string]$name, [array]$src) {
    $a = New-Object System.Collections.Generic.List[double]
    foreach ($r in $src) {
        $prop = $r.$name
        [void]$a.Add((To-Double $prop 0.0))
    }
    return ,$a.ToArray()
}

$wmCpu = Col 'wm_cpu_single' $aliveRows
$wmCpuTotal = Col 'wm_cpu_total' $aliveRows
$wmWs = Col 'wm_ws_mb' $aliveRows
$wmPriv = Col 'wm_priv_mb' $aliveRows
$wmHandles = Col 'wm_handles' $aliveRows
$wmThreads = Col 'wm_threads' $aliveRows
$wmGdi = Col 'wm_gdi' $aliveRows
$wmUser = Col 'wm_user' $aliveRows
$wmUi = Col 'wm_ui_ms' $aliveRows
$sensorPriv = Col 'sensor_priv_mb' $allRows
$vntWs = Col 'vnt_ws_mb' $allRows
$sysCpu = Col 'sys_cpu' $allRows
$sysMem = Col 'sys_mem_used_pct' $allRows
$sysAvail = Col 'sys_avail_mb' $allRows
$harnessPriv = Col 'harness_priv_mb' $allRows
$elapsed = Col 'elapsed_s' $allRows
$flyoutH = Col 'flyout_h_dip' $allRows

# First/last segment medians for leak checks
$segN = [math]::Max(1, [int][math]::Floor($aliveRows.Count * 0.25))
$firstSeg = @($aliveRows | Select-Object -First $segN)
$lastSeg = @($aliveRows | Select-Object -Last $segN)
$leakChecks = @(
    @{ Name = '私有字节 (MB)'; A = Median (Col 'wm_priv_mb' $firstSeg); B = Median (Col 'wm_priv_mb' $lastSeg); Limit = 5.0 },
    @{ Name = '工作集 (MB)'; A = Median (Col 'wm_ws_mb' $firstSeg); B = Median (Col 'wm_ws_mb' $lastSeg); Limit = 25.0 },
    @{ Name = '句柄数'; A = Median (Col 'wm_handles' $firstSeg); B = Median (Col 'wm_handles' $lastSeg); Limit = 100.0 },
    @{ Name = 'GDI 对象'; A = Median (Col 'wm_gdi' $firstSeg); B = Median (Col 'wm_gdi' $lastSeg); Limit = 50.0 },
    @{ Name = 'USER 对象'; A = Median (Col 'wm_user' $firstSeg); B = Median (Col 'wm_user' $lastSeg); Limit = 50.0 }
)
$leakWarn = $false
foreach ($c in $leakChecks) { if (($c.B - $c.A) -gt $c.Limit) { $leakWarn = $true } }

$failures = @()
if ($summary) { $failures = @($summary.failure_list) }
$warnings = @()
if ($summary) { $warnings = @($summary.warning_list) }
$completed = $true
if ($summary -and $summary.completed -eq $false) { $completed = $false }
$verdict = 'PASS'
$verdictClass = 'pass'
if (-not $completed -or $failures.Count -gt 0 -or ($summary -and [int]$summary.crashes -gt 0)) { $verdict = 'FAIL'; $verdictClass = 'fail' }
elseif ($warnings.Count -gt 0 -or $leakWarn) { $verdict = 'WARN'; $verdictClass = 'warn' }

# Hourly / bucket table
$durationActual = 0.0
if ($summary) { $durationActual = [double]$summary.duration_actual_s }
if ($durationActual -le 0 -and $n -gt 0) { $durationActual = (To-Double $rows[-1].elapsed_s) }
$bucket = 3600.0
$bucketLabel = '每小时'
if ($durationActual -lt 7200) { $bucket = 300.0; $bucketLabel = '每 5 分钟' }
if ($durationActual -lt 900) { $bucket = 60.0; $bucketLabel = '每分钟' }
$groups = @{}
foreach ($r in $rows) {
    $b = [int][math]::Floor((To-Double $r.elapsed_s) / $bucket)
    if (-not $groups.ContainsKey($b)) { $groups[$b] = New-Object System.Collections.ArrayList }
    [void]$groups[$b].Add($r)
}
$hourlyHtml = New-Object System.Text.StringBuilder
[void]$hourlyHtml.Append('<table><thead><tr><th>区间</th><th>样本</th><th>WM CPU 均值%</th><th>WM CPU 最大%</th><th>工作集均值 MB</th><th>私有均值 MB</th><th>私有最大 MB</th><th>句柄最大</th><th>GDI 最大</th><th>USER 最大</th><th>Sensor 私有 MB</th><th>UI 最大 ms</th><th>系统 CPU 均值%</th><th>内存占用均值%</th><th>任务栏条最小</th></tr></thead><tbody>')
foreach ($k in ($groups.Keys | Sort-Object)) {
    $g = @($groups[$k])
    $gAlive = @($g | Where-Object { $_.wm_alive -eq '1' })
    $a = @($gAlive | Select-Object -First 1)
    $b = @($g | Select-Object -Last 1)
    $label = ''
    if ($bucket -ge 3600) { $label = '第 ' + ([int]$k + 1) + ' 小时' }
    else { $label = (Fmt ($k * $bucket / 60.0) 0) + '–' + (Fmt (($k + 1) * $bucket / 60.0) 0) + ' 分钟' }
    $cpuVals = Col 'wm_cpu_single' $gAlive
    $wsVals = Col 'wm_ws_mb' $gAlive
    $privVals = Col 'wm_priv_mb' $gAlive
    $hVals = Col 'wm_handles' $gAlive
    $gdiVals = Col 'wm_gdi' $gAlive
    $userVals = Col 'wm_user' $gAlive
    $uiVals = Col 'wm_ui_ms' $gAlive
    $sPriv = Col 'sensor_priv_mb' $g
    $sysCpuVals = Col 'sys_cpu' $g
    $sysMemVals = Col 'sys_mem_used_pct' $g
    $bars = @($g | ForEach-Object { To-Double $_.taskbar_bars 0 } | Sort-Object)
    $barsMin = if ($bars.Count -gt 0) { $bars[0] } else { 0 }
    [void]$hourlyHtml.Append('<tr>')
    [void]$hourlyHtml.Append('<td>' + $label + '</td><td>' + $g.Count + '</td>')
    [void]$hourlyHtml.Append('<td>' + (Fmt (Mean $cpuVals) 2) + '</td><td>' + (Fmt (MaxOf $cpuVals) 2) + '</td>')
    [void]$hourlyHtml.Append('<td>' + (Fmt (Mean $wsVals) 1) + '</td><td>' + (Fmt (Mean $privVals) 1) + '</td><td>' + (Fmt (MaxOf $privVals) 1) + '</td>')
    [void]$hourlyHtml.Append('<td>' + (Fmt (MaxOf $hVals) 0) + '</td><td>' + (Fmt (MaxOf $gdiVals) 0) + '</td><td>' + (Fmt (MaxOf $userVals) 0) + '</td>')
    [void]$hourlyHtml.Append('<td>' + (Fmt (MaxOf $sPriv) 1) + '</td><td>' + (Fmt (MaxOf $uiVals) 1) + '</td>')
    [void]$hourlyHtml.Append('<td>' + (Fmt (Mean $sysCpuVals) 1) + '</td><td>' + (Fmt (Mean $sysMemVals) 1) + '</td><td>' + $barsMin + '</td>')
    [void]$hourlyHtml.Append('</tr>')
}
[void]$hourlyHtml.Append('</tbody></table>')

# Stats table
$statsRows = @(
    @{ Name = 'WM CPU 单核归一化 (%)'; V = $wmCpu; D = 2 },
    @{ Name = 'WM CPU 整机占比 (%)'; V = $wmCpuTotal; D = 3 },
    @{ Name = '工作集 (MB)'; V = $wmWs; D = 2 },
    @{ Name = '私有字节 (MB)'; V = $wmPriv; D = 2 },
    @{ Name = '句柄数'; V = $wmHandles; D = 0 },
    @{ Name = '线程数'; V = $wmThreads; D = 0 },
    @{ Name = 'GDI 对象'; V = $wmGdi; D = 0 },
    @{ Name = 'USER 对象'; V = $wmUser; D = 0 },
    @{ Name = 'UI 响应延迟 (ms)'; V = $wmUi; D = 1 },
    @{ Name = 'SensorHost 私有 (MB)'; V = $sensorPriv; D = 2 },
    @{ Name = 'vnt2_web 工作集 (MB)'; V = $vntWs; D = 2 },
    @{ Name = '系统 CPU (%)'; V = $sysCpu; D = 2 },
    @{ Name = '系统内存占用 (%)'; V = $sysMem; D = 2 },
    @{ Name = '系统可用内存 (MB)'; V = $sysAvail; D = 1 },
    @{ Name = 'Harness+负载 私有 (MB)'; V = $harnessPriv; D = 1 }
)
$statsHtml = New-Object System.Text.StringBuilder
[void]$statsHtml.Append('<table><thead><tr><th>指标</th><th>最小</th><th>中位数</th><th>均值</th><th>最大</th></tr></thead><tbody>')
foreach ($st in $statsRows) {
    $vals = $st.V
    if ($vals.Length -eq 0) { continue }
    [void]$statsHtml.Append('<tr><td>' + (Esc-Html $st.Name) + '</td><td>' + (Fmt (MinOf $vals) $st.D) + '</td><td>' + (Fmt (Median $vals) $st.D) + '</td><td>' + (Fmt (Mean $vals) $st.D) + '</td><td>' + (Fmt (MaxOf $vals) $st.D) + '</td></tr>')
}
[void]$statsHtml.Append('</tbody></table>')

# Leak table
$leakHtml = New-Object System.Text.StringBuilder
[void]$leakHtml.Append('<table><thead><tr><th>指标</th><th>前段中位数</th><th>后段中位数</th><th>变化</th><th>阈值</th><th>判定</th></tr></thead><tbody>')
foreach ($c in $leakChecks) {
    $delta = $c.B - $c.A
    $ok = $delta -le $c.Limit
    [void]$leakHtml.Append('<tr><td>' + (Esc-Html $c.Name) + '</td><td>' + (Fmt $c.A 2) + '</td><td>' + (Fmt $c.B 2) + '</td><td>' + (Fmt $delta 2) + '</td><td>' + (Fmt $c.Limit 1) + '</td><td class="' + $(if ($ok) { 'ok' } else { 'bad' }) + '">' + $(if ($ok) { '通过' } else { '需关注' }) + '</td></tr>')
}
[void]$leakHtml.Append('</tbody></table>')

# Actions summary
$actionGroups = @{}
foreach ($a in $actions) {
    $k = [string]$a.action
    if (-not $actionGroups.ContainsKey($k)) { $actionGroups[$k] = New-Object System.Collections.ArrayList }
    [void]$actionGroups[$k].Add($a)
}
$actionsHtml = New-Object System.Text.StringBuilder
[void]$actionsHtml.Append('<table><thead><tr><th>动作</th><th>次数</th><th>成功</th><th>失败</th><th>平均耗时 ms</th><th>最大耗时 ms</th></tr></thead><tbody>')
foreach ($k in ($actionGroups.Keys | Sort-Object)) {
    $g = @($actionGroups[$k])
    $okCount = @($g | Where-Object { $_.ok -eq $true }).Count
    $fail = $g.Count - $okCount
    $lat = @($g | ForEach-Object { To-Double $_.latency_ms 0 })
    [void]$actionsHtml.Append('<tr><td>' + (Esc-Html $k) + '</td><td>' + $g.Count + '</td><td>' + $okCount + '</td><td>' + $fail + '</td><td>' + (Fmt (Mean $lat) 1) + '</td><td>' + (Fmt (MaxOf $lat) 1) + '</td></tr>')
}
[void]$actionsHtml.Append('</tbody></table>')

# Events list (warn/fail + important info)
$eventHtml = New-Object System.Text.StringBuilder
$interesting = @($events | Where-Object { $_.severity -eq 'fail' -or $_.severity -eq 'warn' -or $_.type -eq 'app_launch' -or $_.type -eq 'app_exit' -or $_.type -eq 'vnt_idle_reclaim' -or $_.type -eq 'load_disk' -or $_.type -eq 'load_gpu_burst' -or $_.type -eq 'load_net_burst' -or $_.type -eq 'settings_restore' -or $_.type -eq 'vnt_restore' })
if ($interesting.Count -gt 400) { $interesting = @($interesting | Select-Object -Last 400) }
[void]$eventHtml.Append('<table><thead><tr><th>时间</th><th>经过 s</th><th>级别</th><th>类型</th><th>消息</th><th>详情</th></tr></thead><tbody>')
foreach ($e in $interesting) {
    $cls = ''
    if ($e.severity -eq 'fail') { $cls = 'bad' } elseif ($e.severity -eq 'warn') { $cls = 'warnrow' }
    [void]$eventHtml.Append('<tr class="' + $cls + '"><td>' + (Esc-Html ([string]$e.ts)) + '</td><td>' + (Fmt (To-Double $e.elapsed 0) 1) + '</td><td>' + (Esc-Html ([string]$e.severity)) + '</td><td>' + (Esc-Html ([string]$e.type)) + '</td><td>' + (Esc-Html ([string]$e.message)) + '</td><td class="detail">' + (Esc-Html ([string]$e.detail)) + '</td></tr>')
}
[void]$eventHtml.Append('</tbody></table>')

# Charts
$chart1 = New-SvgChart '内存占用：工作集 / 私有字节 (MB)' @(
    @{ Name = '工作集 MB'; Color = '#2563eb'; Values = $wmWs },
    @{ Name = '私有字节 MB'; Color = '#dc2626'; Values = $wmPriv }
) -Unit '按存活样本顺序采样（2 秒/点）'
$chart2 = New-SvgChart '句柄数' @(
    @{ Name = '句柄'; Color = '#7c3aed'; Values = $wmHandles }
)
$chart3 = New-SvgChart 'GDI / USER 对象' @(
    @{ Name = 'GDI'; Color = '#0891b2'; Values = $wmGdi },
    @{ Name = 'USER'; Color = '#ea580c'; Values = $wmUser }
)
$chart4 = New-SvgChart 'CPU：WindowsMonitor 单核% / 系统 CPU%' @(
    @{ Name = 'WM 单核%'; Color = '#16a34a'; Values = $wmCpu },
    @{ Name = '系统 CPU%'; Color = '#64748b'; Values = $sysCpu }
)
$chart5 = New-SvgChart 'UI 响应延迟 (SendMessageTimeout WM_NULL, ms)' @(
    @{ Name = '延迟 ms'; Color = '#be123c'; Values = $wmUi }
)
$chart6 = New-SvgChart '系统内存占用 (%) / 可用内存 (MB)' @(
    @{ Name = '内存占用 %'; Color = '#d97706'; Values = $sysMem }
)
$chart7 = New-SvgChart '可用内存 (MB)' @(
    @{ Name = '可用 MB'; Color = '#0f766e'; Values = $sysAvail }
)

# Screenshots
$shotDir = Join-Path $RunDir 'screenshots'
$shots = @()
if (Test-Path -LiteralPath $shotDir) { $shots = @(Get-ChildItem -LiteralPath $shotDir -Filter '*.png' | Sort-Object Name) }
$shotHtml = New-Object System.Text.StringBuilder
$preferred = @('main_', 'settings_light_', 'settings_dark_', 'cpu_', 'network_', 'vnt_connected_', 'paused_', 'hourly_')
$embedded = New-Object System.Collections.ArrayList
foreach ($p in $preferred) {
    foreach ($s in $shots) {
        if ($s.Name.StartsWith($p) -and $embedded.Count -lt 8 -and -not $embedded.Contains($s.Name)) { [void]$embedded.Add($s.Name) }
    }
}
if ($embedded.Count -eq 0 -and $shots.Count -gt 0) { foreach ($s in ($shots | Select-Object -First 8)) { [void]$embedded.Add($s.Name) } }
[void]$shotHtml.Append('<div class="shots">')
foreach ($name in $embedded) {
    [void]$shotHtml.Append('<a href="screenshots/' + [uri]::EscapeDataString($name) + '" target="_blank"><img src="screenshots/' + [uri]::EscapeDataString($name) + '" alt="' + (Esc-Html $name) + '"><span>' + (Esc-Html $name) + '</span></a>')
}
[void]$shotHtml.Append('</div>')
[void]$shotHtml.Append('<p class="muted">截图共 ' + $shots.Count + ' 张，全部位于 <code>screenshots/</code>。截图为 PrintWindow/屏幕抓取，用于人工核对界面渲染（主题、页面、暂停状态、任务栏监控条）。</p>')

$targetDetail = ''
foreach ($e in $events) { if ($e.type -eq 'target') { $targetDetail = [string]$e.detail; break } }
$failListHtml = New-Object System.Text.StringBuilder
foreach ($f in $failures) { [void]$failListHtml.Append('<li>' + (Esc-Html ([string]$f)) + '</li>') }
$warnListHtml = New-Object System.Text.StringBuilder
foreach ($w in $warnings) { [void]$warnListHtml.Append('<li>' + (Esc-Html ([string]$w)) + '</li>') }

$summaryRowsHtml = New-Object System.Text.StringBuilder
$kv = @(
    @('运行目录', $RunDir),
    @('目标程序', $targetDetail),
    @('开始时间', $(if ($summary) { [string]$summary.started } else { '' })),
    @('计划 / 实际时长', $(if ($summary) { (Fmt ([double]$summary.duration_planned_s) 0) + ' s / ' + (Fmt ([double]$summary.duration_actual_s) 1) + ' s' } else { '' })),
    @('采样点', $(if ($summary) { [string]$summary.samples } else { [string]$n })),
    @('崩溃 / 自动恢复 / 重启', $(if ($summary) { [string]$summary.crashes + ' / ' + [string]$summary.recoveries + ' / ' + [string]$summary.app_restarts } else { '' })),
    @('最大 UI 延迟', $(if ($summary) { (Fmt ([double]$summary.max_ui_latency_ms) 1) + ' ms' } else { '' })),
    @('新崩溃转储', $(if ($summary) { [string]$summary.crash_dump_count } else { '' }))
)
foreach ($pair in $kv) {
    [void]$summaryRowsHtml.Append('<tr><th>' + (Esc-Html $pair[0]) + '</th><td>' + (Esc-Html ([string]$pair[1])) + '</td></tr>')
}

$css = @'
* { box-sizing: border-box; }
body { font-family: "Segoe UI", "Microsoft YaHei", sans-serif; margin: 0; background: #f1f5f9; color: #0f172a; }
.wrap { max-width: 1180px; margin: 0 auto; padding: 24px; }
h1 { margin: 0 0 4px; font-size: 24px; }
h2 { margin: 28px 0 12px; font-size: 17px; border-left: 4px solid #2563eb; padding-left: 10px; }
.sub { color: #64748b; font-size: 13px; margin-bottom: 16px; }
.cards { display: flex; flex-wrap: wrap; gap: 12px; margin: 16px 0; }
.card { background: #fff; border: 1px solid #e2e8f0; border-radius: 10px; padding: 12px 16px; min-width: 140px; box-shadow: 0 1px 2px rgba(0,0,0,.04); }
.card .k { color: #64748b; font-size: 12px; }
.card .v { font-size: 20px; font-weight: 700; margin-top: 2px; }
.verdict { border-radius: 10px; padding: 14px 18px; font-size: 18px; font-weight: 700; margin: 12px 0; }
.verdict.pass { background: #dcfce7; color: #166534; border: 1px solid #86efac; }
.verdict.warn { background: #fef3c7; color: #92400e; border: 1px solid #fcd34d; }
.verdict.fail { background: #fee2e2; color: #991b1b; border: 1px solid #fca5a5; }
table { border-collapse: collapse; width: 100%; background: #fff; font-size: 12.5px; margin: 8px 0 4px; }
th, td { border: 1px solid #e2e8f0; padding: 5px 8px; text-align: left; vertical-align: top; }
th { background: #f8fafc; color: #334155; font-weight: 600; }
tr:nth-child(even) td { background: #fbfdff; }
.ok { color: #166534; font-weight: 600; }
.bad { color: #b91c1c; font-weight: 600; }
.warnrow td { background: #fffbeb !important; }
tr.bad td { background: #fef2f2 !important; }
.detail { font-family: Consolas, monospace; font-size: 11px; color: #475569; word-break: break-all; max-width: 420px; }
.chart { background: #fff; border: 1px solid #e2e8f0; border-radius: 10px; padding: 10px 12px; margin: 10px 0; }
.chart-title { font-size: 13px; font-weight: 600; margin-bottom: 4px; color: #1e293b; }
.svgchart { width: 100%; height: 230px; display: block; }
.muted { color: #64748b; font-size: 12px; }
.shots { display: flex; flex-wrap: wrap; gap: 10px; }
.shots a { display: block; width: 220px; text-decoration: none; color: #334155; font-size: 11px; background: #fff; border: 1px solid #e2e8f0; border-radius: 8px; padding: 6px; }
.shots img { width: 100%; display: block; border-radius: 4px; }
.shots span { display: block; margin-top: 4px; word-break: break-all; }
ul { margin: 6px 0 12px 20px; }
code { background: #e2e8f0; padding: 1px 4px; border-radius: 3px; }
.summary-table th { width: 190px; }
'@

$html = New-Object System.Text.StringBuilder
[void]$html.Append('<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>WindowsMonitor 压力测试报告</title><style>' + $css + '</style></head><body><div class="wrap">')
[void]$html.Append('<h1>WindowsMonitor 压力测试报告</h1>')
[void]$html.Append('<div class="sub">运行目录：' + (Esc-Html $RunDir) + '</div>')
[void]$html.Append('<div class="verdict ' + $verdictClass + '">结论：' + $verdict + '（失败 ' + $failures.Count + ' 项，警告 ' + $warnings.Count + ' 项' + $(if ($leakWarn) { '，泄漏判据需关注' } else { '' }) + '）</div>')
[void]$html.Append('<div class="cards">')
[void]$html.Append('<div class="card"><div class="k">计划时长</div><div class="v">' + $(if ($summary) { (Fmt ([double]$summary.duration_planned_s / 3600.0) 2) + ' h' } else { '—' }) + '</div></div>')
[void]$html.Append('<div class="card"><div class="k">实际时长</div><div class="v">' + (Fmt ($durationActual / 3600.0) 2) + ' h</div></div>')
[void]$html.Append('<div class="card"><div class="k">采样点</div><div class="v">' + $(if ($summary) { [string]$summary.samples } else { [string]$n }) + '</div></div>')
[void]$html.Append('<div class="card"><div class="k">崩溃次数</div><div class="v">' + $(if ($summary) { [string]$summary.crashes } else { '—' }) + '</div></div>')
[void]$html.Append('<div class="card"><div class="k">最大 UI 延迟</div><div class="v">' + $(if ($summary) { (Fmt ([double]$summary.max_ui_latency_ms) 0) + ' ms' } else { '—' }) + '</div></div>')
[void]$html.Append('<div class="card"><div class="k">最大私有内存</div><div class="v">' + $(if ($summary) { (Fmt ([double]$summary.max_wm_private_mb) 1) + ' MB' } else { '—' }) + '</div></div>')
[void]$html.Append('<div class="card"><div class="k">最大句柄</div><div class="v">' + $(if ($summary) { [string]$summary.max_wm_handles } else { '—' }) + '</div></div>')
[void]$html.Append('</div>')
[void]$html.Append('<h2>运行信息</h2><table class="summary-table"><tbody>' + $summaryRowsHtml.ToString() + '</tbody></table>')
if ($failures.Count -gt 0) { [void]$html.Append('<h2>失败项</h2><ul class="bad">' + $failListHtml.ToString() + '</ul>') }
if ($warnings.Count -gt 0) { [void]$html.Append('<h2>警告项</h2><ul>' + $warnListHtml.ToString() + '</ul>') }
[void]$html.Append('<h2>资源与稳定性统计</h2>' + $statsHtml.ToString())
[void]$html.Append('<h2>泄漏判据（前 25% 与后 25% 存活样本中位数对比）</h2>' + $leakHtml.ToString())
[void]$html.Append('<h2>趋势图</h2>' + $chart1 + $chart2 + $chart3 + $chart4 + $chart5 + $chart6 + $chart7)
[void]$html.Append('<h2>' + $bucketLabel + '汇总</h2>' + $hourlyHtml.ToString())
[void]$html.Append('<h2>交互与扰动动作</h2>' + $actionsHtml.ToString())
[void]$html.Append('<h2>关键事件</h2>' + $eventHtml.ToString())
[void]$html.Append('<h2>界面截图</h2>' + $shotHtml.ToString())
[void]$html.Append('<p class="muted">本报告由 tools/soak/report.ps1 自动生成；原始数据见同目录 metrics.csv、events.jsonl、actions.jsonl、summary.json。</p>')
[void]$html.Append('</div></body></html>')

$utf8 = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($OutFile, $html.ToString(), $utf8)
Write-Output ("REPORT: " + $OutFile)
Write-Output ("VERDICT: " + $verdict + " failures=" + $failures.Count + " warnings=" + $warnings.Count + " leakWarn=" + $leakWarn)
if ($summary) {
    Write-Output ("samples=" + $summary.samples + " duration=" + $summary.duration_actual_s + "s maxPrivMB=" + $summary.max_wm_private_mb + " maxHandles=" + $summary.max_wm_handles + " maxUiMs=" + $summary.max_ui_latency_ms)
}
