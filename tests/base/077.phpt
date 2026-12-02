--TEST--
parallel worker initializes locale compiler globals
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
	echo 'skip';
}
?>
--FILE--
<?php
$runtime = new parallel\Runtime();

$future = $runtime->run(static function () {
	$tmp = tempnam(sys_get_temp_dir(), 'parallel_locale_');
	$exists = is_string($tmp) && file_exists($tmp);
	if ($exists) {
		unlink($tmp);
	}

	return [
		basename('/tmp/example.txt'),
		pathinfo('/tmp/example.txt', PATHINFO_FILENAME),
		$exists,
	];
});

var_dump($future->value());
?>
--EXPECT--
array(3) {
  [0]=>
  string(11) "example.txt"
  [1]=>
  string(7) "example"
  [2]=>
  bool(true)
}
