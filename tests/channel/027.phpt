--TEST--
Check buffered Channel associative arrays with deleted keys and worker mutation
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\{Channel, Runtime};

$channel = new Channel(2);
$runtime = new Runtime();

/* Literal keys with an IS_UNDEF hole in the middle */
$literal = ['first' => 1, 'removed' => 2, 'last' => 3, 10 => 'ten'];
unset($literal['removed']);

/* Dynamic (non-interned) keys with holes at outer and nested levels */
$decoded = json_decode(
    '{"keep":"yes","gone":99,"nested":{"drop_me":1,"stay":"ok"}}',
    true
);
unset($decoded['gone'], $decoded['nested']['drop_me']);

$future = $runtime->run(static function (Channel $channel): array {
    $a = $channel->recv();
    $b = $channel->recv();

    /* Insert non-interned dynamic keys (forces Zend to clear HASH_FLAG_STATIC_KEYS) */
    $dynA = str_repeat('k', 12) . '_' . count($a);
    $a[$dynA] = 42;

    /* Trigger copy-on-write separation and mutate both copies */
    $aCopy = $a;
    $aCopy['first'] = 100;
    $aCopy[str_repeat('m', 12) . '_copy'] = 'copied';
    unset($a['first']);

    $dynB = str_repeat('n', 12) . '_' . strlen($b['keep']);
    $b[$dynB] = 'added';
    $b['nested'][str_repeat('p', 10) . '_inner'] = 7;

    return [$a, $aCopy, $b];
}, [$channel]);

$channel->send($literal);
$channel->send($decoded);

[$a, $aCopy, $b] = $future->value();

var_dump(
    isset($a['first']),
    isset($a['removed']),
    $a['last'],
    $a[10],
    $a['kkkkkkkkkkkk_3']
);
var_dump(
    $aCopy['first'],
    isset($aCopy['removed']),
    $aCopy['mmmmmmmmmmmm_copy'],
    count($aCopy)
);
var_dump(
    $b['keep'],
    isset($b['gone']),
    isset($b['nested']['drop_me']),
    $b['nested']['stay'],
    $b['nested']['pppppppppp_inner'],
    $b['nnnnnnnnnnnn_3']
);

$runtime->close();
$channel->close();
echo "OK\n";
?>
--EXPECT--
bool(false)
bool(false)
int(3)
string(3) "ten"
int(42)
int(100)
bool(false)
string(6) "copied"
int(5)
string(3) "yes"
bool(false)
bool(false)
string(2) "ok"
int(7)
string(5) "added"
OK
