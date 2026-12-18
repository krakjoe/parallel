--TEST--
Check notification descriptors are created lazily and closed on destruction
--DESCRIPTION--
Verifies that unobserved channels do not allocate notification descriptors and
that observed channels close their descriptors when destroyed.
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

$fdDir = is_dir('/proc/self/fd') ? '/proc/self/fd' : '/dev/fd';
$baseline = count(scandir($fdDir));

$channels = [];

for ($i = 0; $i < 20; $i++) {
    $channel = new Channel(1);
    $channel->send($i);
    $channel->recv();
    $channels[] = $channel;
}

$unobserved = count(scandir($fdDir));

if ($unobserved !== $baseline) {
    printf("FAIL unobserved baseline=%d after=%d\n", $baseline, $unobserved);
    return;
}

foreach ($channels as $channel) {
    $channel->close();
}
unset($channels, $channel);

for ($i = 0; $i < 20; $i++) {
    $channel = new Channel(1);
    $events = new Events();
    $events->addChannel($channel);
    $events->setTimeout(1);

    try {
        $events->poll();
    } catch (Events\Error\Timeout $error) {
    }

    $channel->close();
    unset($events, $channel);
}

$observed = count(scandir($fdDir));

if ($observed !== $baseline) {
    printf("FAIL leak baseline=%d after=%d\n", $baseline, $observed);
    return;
}

echo "OK\n";
?>
--EXPECT--
OK
