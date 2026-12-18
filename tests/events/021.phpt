--TEST--
Check blocking Events::poll() sleeps instead of busy-waiting
--DESCRIPTION--
Functional tests still pass if blocking Events::poll() falls back to busy
polling or leaves a notification pipe raised so select() spins. Measures CPU
time against wall time during a 250ms timeout wait across an idle channel and
buffered channels whose read and write readiness were raised then lowered.
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
} elseif (PHP_OS_FAMILY === 'Windows') {
    echo 'skip Windows retains busy polling';
} elseif (!function_exists('getrusage')) {
    echo 'skip getrusage() unavailable';
}
?>
--FILE--
<?php
use parallel\Channel;
use parallel\Events;

function cpuTime(): float
{
    $usage = getrusage();

    return $usage['ru_utime.tv_sec'] + $usage['ru_utime.tv_usec'] / 1000000
        + $usage['ru_stime.tv_sec'] + $usage['ru_stime.tv_usec'] / 1000000;
}

$idle = new Channel();
$read = new Channel(1);
$write = Channel::make('idle-write', 1);
$write->send(1);

$input = new Events\Input();
$input->add('idle-write', 2);

$events = new Events();
$events->setInput($input);
$events->addChannel($idle);
$events->addChannel($read);
$events->addChannel($write);
$events->setTimeout(1000);

try {
    $events->poll();
} catch (Events\Error\Timeout $error) {
}

$read->send(1);
$read->recv();
$write->recv();
$write->send(1);

$events->setTimeout(250000);
$cpuStart = cpuTime();
$wallStart = hrtime(true);

try {
    $events->poll();
    echo "FAIL unexpected event\n";
    return;
} catch (Events\Error\Timeout $error) {
}

$wall = (hrtime(true) - $wallStart) / 1000000000;
$cpu = cpuTime() - $cpuStart;

if ($wall < 0.20 || ($cpu / $wall) >= 0.25) {
    printf("FAIL wall=%.3fs cpu=%.3fs ratio=%.3f\n", $wall, $cpu, $cpu / $wall);
    return;
}

echo "OK\n";
?>
--EXPECT--
OK
