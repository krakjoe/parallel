--TEST--
Check closures with an unavailable scope after the sender Runtime closes
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\{Channel, Runtime};

$channel = new Channel(Channel::Infinite);
$runtime = new Runtime(__DIR__ . '/015.inc');

$runtime->run(static function (Channel $channel): void {
    $channel->send(ClosureChild::unbound());
}, [$channel]);

$runtime->close();

var_dump($channel->recv()());
?>
--EXPECT--
array(2) {
  [0]=>
  string(33) "parallel\Runtime\Type\Unavailable"
  [1]=>
  string(33) "parallel\Runtime\Type\Unavailable"
}
