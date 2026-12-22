--TEST--
Repeated tasks do not retain a runtime cache per invocation
--SKIPIF--
<?php
if (!extension_loaded('parallel') || !memory_get_usage()) {
    echo 'skip requires parallel with Zend memory manager';
}
?>
--FILE--
<?php
$runtime = new parallel\Runtime();
$task = static function (int $i): int {
    return array_sum([$i]) + array_sum([$i]) + array_sum([$i]) + array_sum([$i])
        + array_sum([$i]) + array_sum([$i]) + array_sum([$i]) + array_sum([$i]);
};
$usage = static fn() => memory_get_usage();
for ($batch = 0; $batch < 2; ++$batch) {
    for ($i = 0; $i < 4096; ++$i) {
        $future = $runtime->run($task, [$i]);
        if ($future->value() !== 8 * $i) {
            throw new Exception('unexpected result');
        }
    }
    $bytes[] = $runtime->run($usage)->value();
}
$runtime->close();
// Allow arena and allocator granularity after the warm-up batch.
var_dump($bytes[1] - $bytes[0] < 65536);
?>
--EXPECT--
bool(true)
