--TEST--
Check buffered Channel preserves repeated and changing record keys
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
$rows = json_decode('[{"id":1,"name":"one"},{"id":2,"name":"two"},{"id":3,"code":"three"}]', true);
$rows[] = ['id' => 4, 'drop' => 1, 'code' => 'four'];
unset($rows[3]['drop']);
$rows[] = ['id' => 5, 'name' => 'five', 9 => true];
$rows[] = ['id' => 6, 'code' => 'six', 'extra' => $rows];
$rows[] = $rows[0];
$rows[] = ['name' => 'seven', 'id' => 7];
$expected = json_encode($rows);
$channel = new parallel\Channel(1);
$channel->send($rows);
unset($rows);
var_dump(json_encode($channel->recv()) === $expected);
?>
--EXPECT--
bool(true)
