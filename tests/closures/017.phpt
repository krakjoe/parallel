--TEST--
Check closures bound to different scopes
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\Channel;

require __DIR__ . '/015.inc';

$channel = new Channel(Channel::Infinite);
$closure = static fn (): string => self::class;

$channel->send(Closure::bind($closure, null, ClosureParent::class));
$channel->send(Closure::bind($closure, null, ClosureChild::class));

var_dump($channel->recv()(), $channel->recv()());
?>
--EXPECT--
string(13) "ClosureParent"
string(12) "ClosureChild"
