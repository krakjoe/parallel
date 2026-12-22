/*
  +----------------------------------------------------------------------+
  | parallel                                                             |
  +----------------------------------------------------------------------+
  | Copyright (c) Florian Engelhardt 2026                                  |
  +----------------------------------------------------------------------+
  | This source file is subject to version 3.01 of the PHP license,      |
  | that is bundled with this package in the file LICENSE, and is        |
  | available through the world-wide-web at the following url:           |
  | http://www.php.net/license/3_01.txt                                  |
  | If you did not receive a copy of the PHP license and are unable to   |
  | obtain it through the world-wide-web, please send a note to          |
  | license@php.net so we can mail you a copy immediately.               |
  +----------------------------------------------------------------------+
  | Author: Florian Engelhardt                                           |
  +----------------------------------------------------------------------+
 */
#ifndef HAVE_PARALLEL_ATOMIC_COMPAT_H
#define HAVE_PARALLEL_ATOMIC_COMPAT_H

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__) && defined(__has_include)
#if __has_include(<stdatomic.h>)
#define PHP_PARALLEL_HAVE_STDATOMIC 1
#endif
#endif

#ifdef PHP_PARALLEL_HAVE_STDATOMIC
#include <stdatomic.h>
#else
#include <stdint.h>
#ifdef _WIN32
#include <intrin.h>
#endif

// shortcut: only atomic_uint and atomic_uintptr_t are emulated; remove when requiring PHP 8.7.
typedef struct _php_parallel_atomic_uint {
#ifdef _WIN32
	volatile LONG value;
#else
	unsigned int value;
#endif
} atomic_uint;

typedef struct _php_parallel_atomic_uintptr {
#ifdef _WIN32
	void *volatile value;
#else
	uintptr_t value;
#endif
} atomic_uintptr_t;

enum { memory_order_relaxed, memory_order_acquire, memory_order_release, memory_order_seq_cst };

#define atomic_init php_parallel_atomic_init
#define atomic_load php_parallel_atomic_load
#define atomic_fetch_add php_parallel_atomic_fetch_add
#define atomic_fetch_sub php_parallel_atomic_fetch_sub
#define atomic_load_explicit php_parallel_atomic_uintptr_load
#define atomic_store_explicit php_parallel_atomic_uintptr_store

static zend_always_inline void php_parallel_atomic_init(atomic_uint *obj, unsigned int desired)
{
	obj->value = desired;
}

static zend_always_inline unsigned int php_parallel_atomic_load(atomic_uint *obj)
{
#ifdef _WIN32
	return (unsigned int)InterlockedCompareExchange(&obj->value, 0, 0);
#elif defined(HAVE_BUILTIN_ATOMIC_CPP11)
	return __atomic_load_n(&obj->value, __ATOMIC_SEQ_CST);
#else
	return __sync_fetch_and_add(&obj->value, 0);
#endif
}

static zend_always_inline unsigned int php_parallel_atomic_fetch_add(atomic_uint *obj, unsigned int operand)
{
#ifdef _WIN32
	return (unsigned int)InterlockedExchangeAdd(&obj->value, (LONG)operand);
#elif defined(HAVE_BUILTIN_ATOMIC_CPP11)
	return __atomic_fetch_add(&obj->value, operand, __ATOMIC_SEQ_CST);
#else
	return __sync_fetch_and_add(&obj->value, operand);
#endif
}

static zend_always_inline unsigned int php_parallel_atomic_fetch_sub(atomic_uint *obj, unsigned int operand)
{
	return php_parallel_atomic_fetch_add(obj, 0u - operand);
}

static zend_always_inline uintptr_t php_parallel_atomic_uintptr_load(const atomic_uintptr_t *obj, int order)
{
	(void)order;
#ifdef _WIN32
#if defined(_M_ARM64) || defined(_M_ARM)
	return (uintptr_t)ReadPointerAcquire(&obj->value);
#else
	void *ptr = obj->value;
	_ReadBarrier();
	return (uintptr_t)ptr;
#endif
#elif defined(HAVE_BUILTIN_ATOMIC_CPP11)
	return __atomic_load_n(&obj->value, __ATOMIC_ACQUIRE);
#else
	uintptr_t ptr = obj->value;
	__sync_synchronize();
	return ptr;
#endif
}

static zend_always_inline void php_parallel_atomic_uintptr_store(atomic_uintptr_t *obj, uintptr_t desired, int order)
{
	(void)order;
#ifdef _WIN32
	InterlockedExchangePointer(&obj->value, (void *)desired);
#elif defined(HAVE_BUILTIN_ATOMIC_CPP11)
	__atomic_store_n(&obj->value, desired, __ATOMIC_RELEASE);
#else
	__sync_synchronize();
	obj->value = desired;
#endif
}

#endif
#endif
