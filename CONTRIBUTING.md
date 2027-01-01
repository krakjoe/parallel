Contributing
============

To ease reproduction of test cases, development, and CI, parallel has adopted docker (with composition) as a core part of the development workflow.

parallel requires a ZTS build of PHP which is built as a separate environment upon which the testing environment relies.

Pull Requests and Commit History
=================================

parallel uses squash merges. Individual commits within a pull request are part
of the development and review process and do not become part of the permanent
commit history. There is no need to squash commits or rewrite history during
review. Prefer adding commits to address review feedback.

Keep the pull request title and description up to date so that they can serve
as the final commit message.

AI-Assisted Contributions
=========================

AI-assisted development is welcome. Contributors may use AI tools to investigate
problems, write code and tests, run benchmarks, and perform Git and GitHub
operations with human approval.

Contributors must review and understand their changes and take full
responsibility for everything they submit. They must be able to explain the
motivation, design decisions, and implications of their changes.

Pull request descriptions must be written by the human contributor in their own
words. Editing an AI-generated description does not satisfy this requirement.
AI-assisted translation and proofreading of human-written text are permitted,
provided they preserve the author's meaning and style.

AI-generated text in other project communications must be clearly labelled and
separated from human-written text.

Substantial AI assistance must be disclosed in the pull request description,
for example:

    Assisted-by: OpenAI Codex

AI agents must not take actions in the project's shared spaces without human
approval.

This policy is inspired by the
[LLVM AI Tool Use Policy](https://llvm.org/docs/AIToolPolicy.html).

Respecting Maintainer Time
=========================

Contributions should provide more value to the project than the effort required
to review and maintain them. Performance improvements should address a
demonstrated problem and explain their relevance to realistic workloads.
Improvements in synthetic benchmarks alone do not necessarily justify
additional complexity, maintenance costs, or correctness risks.

Source Conventions
==================

The source tree deliberately uses a regular module layout. Keep new and modified code consistent with these conventions:

  - Keep each C module in matching `src/<module>.c` and `src/<module>.h` files, including small private headers used only for declarations.
  - Keep module-specific include guards in both files: `HAVE_PARALLEL_<MODULE>` for C files and `HAVE_PARALLEL_<MODULE>_H` for headers.
  - Prefix internal symbols with `php_parallel_` and lifecycle identifiers with `PARALLEL_`.
  - Define lifecycle hooks in pairs: `MINIT` with `MSHUTDOWN`, and `RINIT` with `RSHUTDOWN`. Keep the matching hook even when it is empty, and declare the pair in the module header.
  - Keep initialization hierarchical: `parallel.c` initializes top-level modules, and each module initializes its own submodules. Preserve lifecycle ordering unless a dependency requires changing it.
  - Use the `php_parallel_copy_string*` helpers for strings entering persistent or shared state. Allocate reusable internal keys and labels once as persistent interned strings during `MINIT`, rather than allocating them at each use.
  - Preserve the standard license banner and format C sources and headers with the repository's `.clang-format` configuration.

PHP Services
============

php-[dbg|gcov|asan|release]-[version]

PHP Versions
============

  - 8.0 (no asan support)
  - 8.1
  - 8.2
  - 8.3
  - 8.4
  - 8.5
  - 8.6

Parallel Services
=================

parallel-[dbg|gcov|asan|release]-[version]

Testing
=======

The various kinds of testing you may want to perform are all covered in docker-compose.yml.

In summary, `docker/parallel.test` is a helper for `run-tests.php`, arguments passed to it are forwarded to `run-tests.php`.

Executing:

    docker/parallel.test

Will execute the whole test suite.

Executing:

    docker/parallel.test -d opcache.enable_cli=1 -d opcache.enable=1 -d opcache.jit=disable

Will execute the test suite with opcache enabled (if enabled in the build), and without the JIT

Executing:

    docker/parallel.test --asan

Will execute the test suite with AddressSanitizer support (if enabled in the build).

Testing (an example)
====================

```sh
export PHP_BUILD=asan PHP_VERSION=8.4 PHP_VERSION_MINOR=4 PHP_VERSION_PATCH=1 PHP_SRC_ASAN=enable
docker compose build php
docker compose build parallel
docker compose run --rm parallel
phpize
./configure --enable-parallel
make
./docker/parallel.test --asan
```
