--TEST--
Check closure cache does not return stale cached closure after file change
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
	echo 'skip';
}
if (PHP_VERSION_ID < 80400) {
	echo 'skip - requires PHP 8.4+ for unique closure names';
}
?>
--FILE--
<?php
$f = tempnam(sys_get_temp_dir(), 'par_') . '.php';

// The last two versions differ only in the middle of a multi-buffer file.
$padding = str_repeat(' ', 8192);
foreach (['FIRST', 'SECOND', 'THIRD', 'FINAL'] as $i => $val) {
	$pad = $i < 2 ? '' : $padding;
	file_put_contents($f, "<?php {$pad}return function() { return '$val'; };{$pad}\n");
	if (function_exists('opcache_invalidate')) {
		opcache_invalidate($f, true);
	}
	$r = new \parallel\Runtime();
	$result = $r->run(include $f)->value();
	$r->close();
	echo "$result\n";
}

unlink($f);
?>
--EXPECT--
FIRST
SECOND
THIRD
FINAL
