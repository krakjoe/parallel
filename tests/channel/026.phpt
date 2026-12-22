--TEST--
Check buffered Channel associative arrays with dynamic string keys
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

$payloads = [];
for ($i = 0; $i < 5; $i++) {
    $dynamicKey = str_repeat('dyn_', 2) . $i;
    $json = json_decode(
        sprintf('{"id":%d,"nested":{"label":"row-%d","flag":true}}', $i, $i),
        true
    );
    $json[$dynamicKey] = "val-$i";
    $json[10 + $i] = $i * 2;
    $payloads[] = $json;
}

$future = $runtime->run(static function (Channel $channel, int $count): array {
    $seen = [];
    for ($i = 0; $i < $count; $i++) {
        $row = $channel->recv();
        $dynKey = str_repeat('dyn_', 2) . $i;
        if ($row['id'] !== $i
            || $row['nested']['label'] !== "row-$i"
            || $row['nested']['flag'] !== true
            || $row[$dynKey] !== "val-$i"
            || $row[10 + $i] !== $i * 2
        ) {
            throw new RuntimeException("mismatch at $i");
        }
        $seen[] = $row;
        unset($row);
    }
    return $seen[count($seen) - 1];
}, [$channel, count($payloads)]);

foreach ($payloads as $payload) {
    $channel->send($payload);
}

$last = $future->value();
var_dump($last['id'], $last['nested']['label'], $last['dyn_dyn_4'], $last[14]);

/* Leave an unread associative array in a buffered channel to exercise persistent dtor directly. */
$unread = new Channel(2);
$unread->send(json_decode('{"drop_a":1,"drop_b":{"inner":"x"}}', true));
unset($unread);

$runtime->close();
$channel->close();
echo "OK\n";
?>
--EXPECT--
int(4)
string(5) "row-4"
string(5) "val-4"
int(8)
OK
