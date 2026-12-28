--TEST--
Check buffered Channel receives objects with dynamic properties after the sender Runtime closes (GH-420)
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\{Channel, Runtime};

require __DIR__ . '/028.inc';

$channel = new Channel(Channel::Infinite);
$runtime = new Runtime(__DIR__ . '/028.inc');

$runtime->run(static function (Channel $channel): void {
    $message = new ChannelDynamicMessage();
    $message->list = [1, str_repeat('a', 3)];
    $message->dynamic = str_repeat('b', 3);
    $channel->send($message);
}, [$channel]);

$runtime->close();

$message = $channel->recv();
var_dump($message);

/* the properties table must belong to the received object */
$message->declared = 'changed';
unset($message->list);
foreach ($message as $name => $value) {
    echo $name, ' => ', $value, "\n";
}
?>
--EXPECTF--
object(ChannelDynamicMessage)#%d (4) {
  ["declared"]=>
  string(8) "declared"
  ["list"]=>
  array(2) {
    [0]=>
    int(1)
    [1]=>
    string(3) "aaa"
  }
  ["uninitialized"]=>
  uninitialized(int)
  ["number":protected]=>
  int(1)
  ["dynamic"]=>
  string(3) "bbb"
}
declared => changed
dynamic => bbb
