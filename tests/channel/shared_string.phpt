--TEST--
Repeated strings share storage within a channel message and separate on write
--SKIPIF--
<?php
if (!extension_loaded('parallel') || !memory_get_usage()) {
    echo 'skip requires parallel with Zend memory manager';
}
?>
--FILE--
<?php
$channel = new parallel\Channel(2);
$template = str_repeat("a\0b", 4096);
$metadata = str_repeat("a\0c", 4096);
$rows = [];
for ($i = 0; $i < 64; ++$i) {
    $rows[] = [$template, (string) $i, $metadata];
}
$channel->send($rows);
$channel->send($rows);
$before = memory_get_usage();
$copy = $channel->recv();
// Separate copies of either string alone would require at least 768 KiB.
var_dump(memory_get_usage() - $before < 256 * 1024);
var_dump($copy === $rows);
$copy[0][0][0] = 'X';
$copy[1][2][0] = 'Y';
var_dump($copy[0][0][0], $copy[1][2][0]);
var_dump($copy[1][0] === $template, $copy[0][2] === $metadata);
var_dump($channel->recv() === $rows);
?>
--EXPECT--
bool(true)
bool(true)
string(1) "X"
string(1) "Y"
bool(true)
bool(true)
bool(true)
