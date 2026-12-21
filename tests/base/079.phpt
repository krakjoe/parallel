--TEST--
Future::cancel() does not delete a queued task after schedule handle reuse
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
	die("skip parallel not loaded");
}
?>
--FILE--
<?php
$sync = \parallel\Channel::make("cancel_handle_reuse_sync");

for ($round = 0; $round < 10; $round++) {
	$runtime = new \parallel\Runtime();
	$results = new \parallel\Channel(\parallel\Channel::Infinite);

	$future = $runtime->run(static function () {
		$sync = \parallel\Channel::open("cancel_handle_reuse_sync");
		$sync->recv();
		unset($sync);

		for ($i = 0; $i < 2000; $i++) {
			usleep(1000);
		}
	});

	/* Wait until the first task has been popped and its schedule node freed. */
	$sync->send(true);

	$queued = 1000;
	for ($i = 0; $i < $queued; $i++) {
		$runtime->run(static function (\parallel\Channel $results) {
			$results->send(1);
		}, [$results]);
	}

	if (!$future->cancel() || !$future->cancelled()) {
		echo "cancel failed on round $round\n";
		break;
	}

	$runtime->close();
	$results->close();

	$executed = 0;
	try {
		while ($results->recv()) {
			$executed++;
		}
	} catch (\parallel\Channel\Error\Closed $e) {
	}

	if ($executed !== $queued) {
		echo "round $round: expected $queued, got $executed\n";
		break;
	}
}

$sync->close();
echo "OK\n";
?>
--EXPECT--
OK
