--TEST--
Buffered messages preserve object identity within a copy and isolate successive snapshots
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
$channel = new parallel\Channel(3);
$item = (object) ['version' => 1];
$message = [$item, $item];

$channel->send($message);
$item->version = 2;
$channel->send($message);

$rows = [];
for ($i = 0; $i < 300; ++$i) {
    $rows[] = [$item, $i];
}
$channel->send($rows);
$first = $channel->recv();
$second = $channel->recv();
$batch = $channel->recv();

$item->version = 3;
$channel->send($message);
$last = $channel->recv();

var_dump($first[0] === $first[1], $first[0] !== $second[0]);
var_dump($batch[0][0] === $batch[299][0], $batch[0][0] !== $second[0]);
var_dump($first[0]->version, $second[0]->version, $batch[299][0]->version, $last[0]->version);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
int(1)
int(2)
int(2)
int(3)
