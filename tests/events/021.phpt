--TEST--
Check blocking Events::poll() sleeps instead of busy-waiting
--DESCRIPTION--
Functional tests still pass if blocking Events::poll() silently falls back to
busy-polling or leaves a readiness pipe raised so select() spins. Measures
process CPU time against wall time while waiting on timeouts for fresh idle
targets (unbuffered/buffered Channels and a pending Future) and for buffered
Channels whose read and write readiness were raised then lowered. Locks in the
idle CPU reduction on POSIX systems.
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
use parallel\Runtime;

const WAIT_MICROSECONDS = 250000;
const MIN_WALL_SECONDS = 0.20;
const MAX_CPU_RATIO = 0.25;

function cpuTime(): float
{
    $usage = getrusage();

    return $usage['ru_utime.tv_sec'] + $usage['ru_utime.tv_usec'] / 1000000
        + $usage['ru_stime.tv_sec'] + $usage['ru_stime.tv_usec'] / 1000000;
}

function assertIdleWait(string $label, Events $events): bool
{
    $events->setTimeout(WAIT_MICROSECONDS);
    $cpuStart = cpuTime();
    $wallStart = hrtime(true);

    try {
        $events->poll();
        echo "FAIL {$label} unexpected event\n";
        return false;
    } catch (Events\Error\Timeout $error) {
    }

    $wall = (hrtime(true) - $wallStart) / 1000000000;
    $cpu = cpuTime() - $cpuStart;
    $ratio = $wall > 0 ? $cpu / $wall : 1.0;

    if ($wall < MIN_WALL_SECONDS || $ratio >= MAX_CPU_RATIO) {
        printf("FAIL %s wall=%.3fs cpu=%.3fs ratio=%.3f\n", $label, $wall, $cpu, $ratio);
        return false;
    }

    return true;
}

// Case 1: fresh idle targets (unbuffered read/write, buffered read, pending Future).
$started = new Channel();
$release = new Channel();
$runtime = new Runtime();
$future = $runtime->run(static function (Channel $started, Channel $release): int {
    $started->send(true);
    $release->recv();

    return 42;
}, [$started, $release]);
$started->recv();

$idle = new Events();
$input = new Events\Input();
$writeTarget = Channel::make('idle-fresh-write');
$input->add('idle-fresh-write', 1);
$idle->setInput($input);
$idle->addChannel($writeTarget);

for ($i = 0; $i < 4; $i++) {
    $idle->addChannel(new Channel());
    $idle->addChannel(new Channel(1));
}

$idle->addFuture('pending', $future);

if (!assertIdleWait('fresh', $idle)) {
    $release->send(true);
    $future->value();
    $writeTarget->close();
    $started->close();
    $release->close();
    return;
}

$release->send(true);
$future->value();
$writeTarget->close();
$started->close();
$release->close();

// Case 2: readiness raised then lowered on observed buffered Channels (read and write).
$read = new Channel(1);
$write = Channel::make('idle-lowered-write', 1);
$write->send(1);

$lowered = new Events();
$loweredInput = new Events\Input();
$loweredInput->add('idle-lowered-write', 2);
$lowered->setInput($loweredInput);
$lowered->addChannel($read);
$lowered->addChannel($write);
$lowered->setTimeout(1000);

try {
    $lowered->poll();
} catch (Events\Error\Timeout $error) {
}

// Raise then lower read readiness.
$read->send(1);
$read->recv();

// Raise then lower write readiness.
$write->recv();
$write->send(1);

if (!assertIdleWait('lowered', $lowered)) {
    $read->close();
    $write->close();
    return;
}

$read->close();
$write->close();

echo "OK\n";
?>
--EXPECT--
OK
