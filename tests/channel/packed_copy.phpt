--TEST--
Check packed arrays grow and preserve shared objects after a buffered channel copy
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
$channel = new parallel\Channel(1);
$shared = (object) ['id' => 42];
$row = range(0, 15);
unset($row[3]);
$channel->send([[$row, $shared], [$row, $shared], (object) ['id' => 42]]);

[$first, $second, $other] = $channel->recv();
$first[0][] = 16;
$first[0]['label'] = 'updated';
var_dump($first[0] === $row + [16 => 16, 'label' => 'updated']);
var_dump($second[0] === $row);
var_dump($first[1] === $second[1], $first[1] !== $other);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
