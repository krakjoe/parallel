--TEST--
Check buffered Channel receives objects with dynamic properties of an unavailable class (GH-420)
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
$runtime = new Runtime(__DIR__ . '/028.inc');

$runtime->run(static function (Channel $channel): void {
    $message = new ChannelDynamicMessage();
    $message->dynamic = 'dynamic';
    $channel->send($message);
}, [$channel]);

$runtime->close();

var_dump($channel->recv());
?>
--EXPECTF--
object(parallel\Runtime\Type\Unavailable)#%d (1) {
  ["dynamic"]=>
  string(7) "dynamic"
}
