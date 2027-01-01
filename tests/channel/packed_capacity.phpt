--TEST--
A buffered channel drops unused packed array capacity and preserves holes
--SKIPIF--
<?php
if (!extension_loaded('parallel') || PHP_VERSION_ID < 80200 || !memory_get_usage()) {
    echo 'skip requires parallel with PHP 8.2+ and the Zend memory manager';
}
?>
--FILE--
<?php
$channel = new parallel\Channel(1);
$values = range(0, 32767);
while (count($values) > 16) {
    array_pop($values);
}
for ($i = 1; $i < 15; ++$i) {
    unset($values[$i]);
}

$channel->send($values);
$before = memory_get_usage();
$copy = $channel->recv();
var_dump(memory_get_usage() - $before < 65536);
var_dump($copy === [0 => 0, 15 => 15]);

$copy[] = 16;
var_dump($copy === [0 => 0, 15 => 15, 16 => 16]);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
