--TEST--
Check closures keep their scopes after the sender Runtime closes
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\{Channel, Runtime};

require __DIR__ . '/015.inc';

foreach ([1, Channel::Infinite] as $capacity) {
    $channel = new Channel($capacity);
    $runtime = new Runtime(__DIR__ . '/015.inc');

    $runtime->run(static function (Channel $channel): void {
        $channel->send([ClosureChild::unbound(), (new ClosureChild)->bound()]);
    }, [$channel]);

    $runtime->close();

    foreach ($channel->recv() as $closure) {
        echo implode(', ', $closure()), "\n";
    }
}

$runtime = new Runtime(__DIR__ . '/015.inc');

$future = $runtime->run(static function (): Closure {
    return ClosureChild::unbound();
});

$runtime->close();

echo implode(', ', $future->value()()), "\n";
?>
--EXPECT--
ClosureParent, ClosureChild
ClosureParent, ClosureChild, ClosureChild
ClosureParent, ClosureChild
ClosureParent, ClosureChild, ClosureChild
ClosureParent, ClosureChild
