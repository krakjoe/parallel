--TEST--
Check notification descriptors are created lazily and closed on destruction
--DESCRIPTION--
Locks in two resource guarantees for notification-driven Events:
1. Unobserved Channels and Futures must not allocate notification descriptors,
   preserving zero overhead for code that does not use Events.
2. Observed Channels (read and write) and Futures must close their notification
   descriptors when destroyed so repeated observation does not leak FDs.
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
} elseif (PHP_OS_FAMILY === 'Windows') {
    echo 'skip Windows does not allocate notification descriptors';
} elseif (!is_dir('/proc/self/fd') && !is_dir('/dev/fd')) {
    echo 'skip fd directory unavailable';
}
?>
--FILE--
<?php
use parallel\Channel;
use parallel\Events;
use parallel\Runtime;

const COUNT = 100;
const MAX_FD_DRIFT = 4;

$fdDir = is_dir('/proc/self/fd') ? '/proc/self/fd' : '/dev/fd';

function openFdCount(string $fdDir): int
{
    return count(scandir($fdDir));
}

// Warm up Runtime before taking baseline so worker thread setup does not skew FD count.
$runtime = new Runtime();
$runtime->run(static function (): int {
    return 1;
})->value();

$baseline = openFdCount($fdDir);

// 1. Unobserved Channels and Futures must not allocate descriptors.
$channels = [];
$futures = [];

for ($i = 0; $i < COUNT; $i++) {
    $channel = new Channel(1);
    $channel->send($i);
    $channel->recv();
    $channels[] = $channel;
}

for ($i = 0; $i < 20; $i++) {
    $future = $runtime->run(static function (int $value): int {
        return $value;
    }, [$i]);
    $future->value();
    $futures[] = $future;
}

$afterUnobserved = openFdCount($fdDir);

if ($afterUnobserved - $baseline > MAX_FD_DRIFT) {
    printf("FAIL unobserved baseline=%d after=%d\n", $baseline, $afterUnobserved);
    return;
}

foreach ($channels as $channel) {
    $channel->close();
}
unset($channels, $channel, $futures);

// 2. Observed Channels (read + write) and Futures must release descriptors on destruction.
for ($i = 0; $i < COUNT; $i++) {
    $read = new Channel(1);
    $write = Channel::make('fd-write-' . $i, 1);
    $write->send(1);

    $input = new Events\Input();
    $input->add('fd-write-' . $i, 2);

    $events = new Events();
    $events->setInput($input);
    $events->addChannel($read);
    $events->addChannel($write);
    $events->setTimeout(1);

    try {
        $events->poll();
    } catch (Events\Error\Timeout $error) {
    }

    $read->close();
    $write->close();
    unset($events, $input, $read, $write);
}

$started = new Channel();
$release = new Channel();

for ($i = 0; $i < 20; $i++) {
    $future = $runtime->run(static function (Channel $started, Channel $release): int {
        $started->send(true);
        $release->recv();
        return 1;
    }, [$started, $release]);
    $started->recv();

    $events = new Events();
    $events->addFuture('f', $future);
    $events->setTimeout(1);

    try {
        $events->poll();
    } catch (Events\Error\Timeout $error) {
    }

    $release->send(true);
    $future->value();
    unset($events, $future);
}

$started->close();
$release->close();

$afterObserved = openFdCount($fdDir);

if ($afterObserved - $baseline > MAX_FD_DRIFT) {
    printf("FAIL leak baseline=%d after=%d\n", $baseline, $afterObserved);
    return;
}

echo "OK\n";
?>
--EXPECT--
OK
