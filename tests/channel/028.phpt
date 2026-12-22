--TEST--
Check buffered Channel copies mixed keys and nested arrays across the key batching threshold
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\Channel;

$channel = new Channel(1);
foreach ([2, 64, 65] as $size) {
    $row = ['first' => ['nested' => 'value']];
    for ($i = 1; $i < $size; ++$i) {
        $row[$i === 3 ? 42 : 'field' . $i] = $i;
    }
    if ($size > 2) {
        unset($row['field1'], $row['field2']);
    }
    $channel->send($row);
    var_dump($channel->recv() === $row);
}
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
