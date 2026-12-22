--TEST--
Check interned string table handles long keys, table overflow fallback, and concurrent workers
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\Channel;
use parallel\Runtime;

$longKey = str_repeat('k', 300);

// 1. Mix of short keys (interned), long key (>256B fallback), empty key, int key, and unset hole
$ch = new Channel(2);
$row = ['id' => 1, 'name' => 'first', '' => 'empty', $longKey => 'long-val', 42 => 'int-key', 'drop' => 1];
unset($row['drop']);
$ch->send($row);
var_dump($ch->recv() === $row);

// 2. Exceed 81,920 unique keys across 4 concurrent workers to exercise full-table fallback
$runtimes = [];
for ($w = 0; $w < 4; $w++) {
    $runtimes[] = new Runtime();
}

$job = static function (int $worker, string $longKey): array {
    $batch = ['id' => $worker, $longKey => $worker];
    for ($i = 0; $i < 21000; $i++) {
        $batch["w{$worker}_k{$i}"] = $i;
    }
    return $batch;
};

$futures = [];
foreach ($runtimes as $w => $rt) {
    $futures[] = $rt->run($job, [$w, $longKey]);
}

$ok = true;
foreach ($futures as $w => $f) {
    $res = $f->value();
    if (
        count($res) !== 21002 ||
        $res['id'] !== $w ||
        $res[$longKey] !== $w ||
        $res["w{$w}_k0"] !== 0 ||
        $res["w{$w}_k20999"] !== 20999
    ) {
        $ok = false;
    }
}
var_dump($ok);

// 3. Subsequent array with both existing interned keys and new post-overflow fallback keys
$after = ['id' => 99, 'name' => 'still-interned', 'post_overflow_key' => 'fallback', $longKey => 'long'];
$ch->send($after);
var_dump($ch->recv() === $after);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
