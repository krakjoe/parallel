/*
  +----------------------------------------------------------------------+
  | parallel                                                             |
  +----------------------------------------------------------------------+
  | Copyright (c) Joe Watkins 2019-2024                                  |
  +----------------------------------------------------------------------+
  | This source file is subject to version 3.01 of the PHP license,      |
  | that is bundled with this package in the file LICENSE, and is        |
  | available through the world-wide-web at the following url:           |
  | http://www.php.net/license/3_01.txt                                  |
  | If you did not receive a copy of the PHP license and are unable to   |
  | obtain it through the world-wide-web, please send a note to          |
  | license@php.net so we can mail you a copy immediately.               |
  +----------------------------------------------------------------------+
  | Author: krakjoe                                                      |
  +----------------------------------------------------------------------+
 */
#ifndef HAVE_PARALLEL_COPY
#define HAVE_PARALLEL_COPY

#include "parallel.h"

#include "php_network.h"
#include "php_streams.h"

#define PARALLEL_STRING_SLOTS (1u << 17)
#define PARALLEL_STRING_MASK (PARALLEL_STRING_SLOTS - 1)
#define PARALLEL_STRING_MAX_COUNT ((PARALLEL_STRING_SLOTS * 5) / 8)
#define PARALLEL_STRING_MAX_INTERN_LEN 256

TSRM_TLS struct {
	HashTable                    scope;
	zval                         unavailable;
	php_parallel_copy_context_t *context;
} php_parallel_copy_globals;

static struct {
	pthread_mutex_t   mutex;
	atomic_uintptr_t *slots;
	uint32_t          count;
	atomic_uint       full;
	HashTable         overflow;
} php_parallel_copy_strings = {PTHREAD_MUTEX_INITIALIZER};

zend_class_entry *php_parallel_copy_type_unavailable_ce;
zend_class_entry *php_parallel_copy_object_unavailable_ce;

#define PCG(e) php_parallel_copy_globals.e
#define PCS(e) php_parallel_copy_strings.e

static void           php_parallel_copy_zval_persistent(zval *dest, zval *source,
                                                        zend_string *(*php_parallel_copy_string_func)(zend_string *),
                                                        void *(*php_parallel_copy_memory_func)(void *source, zend_long size),
                                                        php_parallel_copy_storage_t storage);
static void          *php_parallel_copy_mem_persistent(void *source, zend_long size);

static const uint32_t php_parallel_copy_uninitialized_bucket[-HT_MIN_MASK] = {HT_INVALID_IDX, HT_INVALID_IDX};

static void           php_parallel_copy_string_free(zval *zv) { free(Z_PTR_P(zv)); }

static zend_always_inline zend_string *php_parallel_copy_string_ex(zend_string *source, bool persistent)
{
	zend_string *dest = zend_string_alloc(ZSTR_LEN(source), persistent);

	memcpy(ZSTR_VAL(dest), ZSTR_VAL(source), ZSTR_LEN(source));

	ZSTR_VAL(dest)[ZSTR_LEN(dest)] = 0;

	ZSTR_LEN(dest) = ZSTR_LEN(source);
	ZSTR_H(dest) = ZSTR_H(source);

	return dest;
}

static zend_always_inline uint32_t php_parallel_string_slot_index(zend_ulong h)
{
	/* Spread sequential DJBX33A hashes (e.g. "col_0", "col_1") to avoid linear-probing clusters. */
#if SIZEOF_ZEND_LONG == 8
	h ^= h >> 33;
	h *= 0xff51afd7ed558ccdULL;
	h ^= h >> 33;
#else
	h ^= h >> 16;
	h *= 0x85ebca6bU;
	h ^= h >> 13;
#endif
	return (uint32_t)h & PARALLEL_STRING_MASK;
}

static zend_always_inline zend_string *php_parallel_copy_string_new_interned(zend_string *source, zend_ulong h)
{
	zend_string *dest = php_parallel_copy_string_ex(source, 1);

	ZSTR_H(dest) = h;
	GC_SET_REFCOUNT(dest, 2);
	GC_TYPE_INFO(dest) = IS_STRING | ((IS_STR_INTERNED | IS_STR_PERMANENT) << GC_FLAGS_SHIFT);

	return dest;
}

static zend_always_inline zend_string *php_parallel_copy_string_table_find(zend_string *source, zend_ulong h)
{
	uint32_t idx = php_parallel_string_slot_index(h);

	for (;;) {
		zend_string *s = (zend_string *)atomic_load_explicit(&PCS(slots)[idx], memory_order_acquire);

		if (!s) {
			return NULL;
		}

		if (ZSTR_H(s) == h && zend_string_equals(s, source)) {
			return s;
		}

		idx = (idx + 1) & PARALLEL_STRING_MASK;
	}
}

static zend_string *php_parallel_copy_string_try_intern(zend_string *source)
{
	zend_ulong   h;
	zend_string *dest;

	if (!PCS(slots) || ZSTR_LEN(source) > PARALLEL_STRING_MAX_INTERN_LEN) {
		return NULL;
	}

	h = zend_string_hash_val(source);

	if ((dest = php_parallel_copy_string_table_find(source, h))) {
		return dest;
	}

	if (atomic_load(&PCS(full))) {
		return NULL;
	}

	pthread_mutex_lock(&PCS(mutex));

	if (!(dest = php_parallel_copy_string_table_find(source, h))) {
		if (PCS(count) >= PARALLEL_STRING_MAX_COUNT) {
			if (!atomic_load(&PCS(full))) {
				atomic_fetch_add(&PCS(full), 1);
			}
		} else {
			uint32_t idx = php_parallel_string_slot_index(h);

			dest = php_parallel_copy_string_new_interned(source, h);

			while (atomic_load_explicit(&PCS(slots)[idx], memory_order_relaxed)) {
				idx = (idx + 1) & PARALLEL_STRING_MASK;
			}

			atomic_store_explicit(&PCS(slots)[idx], (uintptr_t)dest, memory_order_release);
			PCS(count)++;

			if (PCS(count) >= PARALLEL_STRING_MAX_COUNT) {
				atomic_fetch_add(&PCS(full), 1);
			}
		}
	}

	pthread_mutex_unlock(&PCS(mutex));

	return dest;
}

zend_string *php_parallel_copy_string_interned(zend_string *source)
{
	zend_string *dest = php_parallel_copy_string_try_intern(source);

	if (dest) {
		return dest;
	}

	pthread_mutex_lock(&PCS(mutex));

	if (!(dest = zend_hash_find_ptr(&PCS(overflow), source))) {
		dest = php_parallel_copy_string_new_interned(source, zend_string_hash_val(source));
		zend_hash_add_ptr(&PCS(overflow), dest, dest);
	}

	pthread_mutex_unlock(&PCS(mutex));

	return dest;
}

static zend_always_inline void php_parallel_copy_string_dtor(zend_string *source, bool persistent)
{
	if (ZSTR_IS_INTERNED(source)) {
		return;
	}

	if (GC_DELREF(source) == 0) {
		pefree(source, persistent);
	}
}

static zend_always_inline zend_string *php_parallel_copy_string_ctor(zend_string *source, bool persistent)
{
	if (ZSTR_IS_INTERNED(source)) {
		zend_string *dest = php_parallel_copy_string_try_intern(source);

		if (dest) {
			return dest;
		}
	}

	return php_parallel_copy_string_ex(source, persistent);
}

zend_string *php_parallel_copy_string(zend_string *source, bool persistent)
{
	return php_parallel_copy_string_ctor(source, persistent);
}

zend_class_entry *php_parallel_copy_scope(zend_class_entry *class)
{
	zend_class_entry *scope, *exists_ce;

	if (class->ce_flags & ZEND_ACC_IMMUTABLE) {
		exists_ce = zend_lookup_class_ex(class->name, NULL, ZEND_FETCH_CLASS_NO_AUTOLOAD);
		if (exists_ce) {
			return class;
		}
	}

	if ((scope = zend_hash_index_find_ptr(&PCG(scope), (zend_ulong)class))) {
		return scope;
	}

#ifdef ZSTR_HAS_CE_CACHE
	void *caching = NULL;

	if (ZSTR_HAS_CE_CACHE(class->name) && ZSTR_VALID_CE_CACHE(class->name)) {
		caching = ZSTR_GET_CE_CACHE(class->name);
		ZSTR_SET_CE_CACHE(class->name, NULL);
	}
#endif

	scope = zend_lookup_class(class->name);

#ifdef ZSTR_HAS_CE_CACHE
	if (caching) {
		ZSTR_SET_CE_CACHE(class->name, caching);
	}
#endif

	if (!scope) {
		return php_parallel_copy_type_unavailable_ce;
	}

	return zend_hash_index_update_ptr(&PCG(scope), (zend_ulong)class, scope);
}

static zend_always_inline zend_long php_parallel_copy_resource_ctor(zend_resource *source, bool persistent)
{
#ifndef _WIN32
	if (source->type == php_file_le_stream() || source->type == php_file_le_pstream()) {
		int fd;

		if (php_stream_cast((php_stream *)source->ptr, PHP_STREAM_AS_FD, (void *)&fd, 0) == SUCCESS) {
			return (zend_long)fd;
		}
	}
#endif
	return -1;
}

static zend_always_inline HashTable *php_parallel_copy_hash_persistent_inline(
    HashTable *source, zend_string *(*php_parallel_copy_string_func)(zend_string *),
    void *(*php_parallel_copy_memory_func)(void *source, zend_long size), php_parallel_copy_storage_t storage)
{
	HashTable                   *ht;
	uint32_t                     idx;

	php_parallel_copy_context_t *context, *restore;

	context = php_parallel_copy_context_start(PHP_PARALLEL_COPY_DIRECTION_PERSISTENT, &restore);

	if ((ht = php_parallel_copy_context_find(context, source))) {
		GC_ADDREF(ht);
		php_parallel_copy_context_end(context, restore);
		return ht;
	} else {
		ht = php_parallel_copy_memory_func(source, sizeof(HashTable));
		php_parallel_copy_context_insert(context, source, ht);
	}

	switch (storage) {
	case PHP_PARALLEL_COPY_STORAGE_CACHE_POOL:
		/*
		 * Cache pool arrays are shared across all threads. Since
		 * IS_TYPE_REFCOUNTED is cleared on cached zvals, the VM won't
		 * manage the refcount. We set refcount=2 so that when the VM
		 * checks "should I separate this array?", it sees refcount > 1
		 * and triggers copy-on-write, preventing corruption of shared data.
		 */
		GC_SET_REFCOUNT(ht, 2);
		break;

	case PHP_PARALLEL_COPY_STORAGE_PERSISTENT:
		/*
		 * Per-instance persistent arrays (e.g., closure static variables)
		 * are private and freed via destructor. Use standard refcount=1
		 * for proper lifetime management.
		 */
		GC_SET_REFCOUNT(ht, 1);
		break;
	}
	GC_SET_PERSISTENT_TYPE(ht, GC_ARRAY);
	GC_ADD_FLAGS(ht, IS_ARRAY_IMMUTABLE);

	ht->pDestructor = ZVAL_PTR_DTOR;

	ht->u.flags |= HASH_FLAG_STATIC_KEYS;
	if (ht->nNumUsed == 0) {
		ht->u.flags = HASH_FLAG_UNINITIALIZED;
		ht->nNextFreeElement = 0;
		ht->nTableMask = HT_MIN_MASK;
		HT_SET_DATA_ADDR(ht, &php_parallel_copy_uninitialized_bucket);
		php_parallel_copy_context_end(context, restore);
		return ht;
	}

#if PHP_VERSION_ID >= 80200
	// if array is packed, copy it as packed
	if (HT_IS_PACKED(ht)) {
		HT_SET_DATA_ADDR(ht, php_parallel_copy_memory_func(HT_GET_DATA_ADDR(source),
		                                                   HT_PACKED_SIZE_EX(source->nTableSize, HT_MIN_MASK)));

		for (idx = 0; idx < ht->nNumUsed; idx++) {
			zval *zv = ht->arPacked + idx;

			if (Z_TYPE_P(zv) == IS_UNDEF)
				continue;

			if (Z_OPT_REFCOUNTED_P(zv)) {
				php_parallel_copy_zval_persistent(zv, zv, php_parallel_copy_string_func, php_parallel_copy_memory_func,
				                                  storage);
			}
		}
		ht->nNextFreeElement = ht->nNumUsed;
		php_parallel_copy_context_end(context, restore);
		return ht;
	}
#endif
	ht->nNextFreeElement = 0;
	ht->nInternalPointer = 0;

	HT_SET_DATA_ADDR(ht, php_parallel_copy_memory_func(HT_GET_DATA_ADDR(source), HT_SIZE(source)));

	for (idx = 0; idx < ht->nNumUsed; idx++) {
		Bucket *p = ht->arData + idx;

		if (Z_TYPE(p->val) == IS_UNDEF)
			continue;

		if (p->key) {
			if (storage == PHP_PARALLEL_COPY_STORAGE_CACHE_POOL) {
				p->key = php_parallel_copy_string_interned(p->key);
			} else {
				zend_string *interned = php_parallel_copy_string_try_intern(p->key);

				if (interned) {
					p->key = interned;
				} else {
					p->key = php_parallel_copy_string_ex(p->key, 1);
					ht->u.flags &= ~HASH_FLAG_STATIC_KEYS;
				}
			}
		} else if ((zend_long)p->h >= (zend_long)ht->nNextFreeElement) {
			ht->nNextFreeElement = p->h + 1;
		}

		if (Z_OPT_REFCOUNTED(p->val)) {
			php_parallel_copy_zval_persistent(&p->val, &p->val, php_parallel_copy_string_func,
			                                  php_parallel_copy_memory_func, storage);
		}
	}
	php_parallel_copy_context_end(context, restore);
	return ht;
}

static zend_always_inline HashTable *php_parallel_copy_hash_thread(HashTable *source)
{
	HashTable                   *ht;

	php_parallel_copy_context_t *context, *restore;

	context = php_parallel_copy_context_start(PHP_PARALLEL_COPY_DIRECTION_THREAD, &restore);

	if ((ht = php_parallel_copy_context_find(context, source))) {
		GC_ADDREF(ht);
		php_parallel_copy_context_end(context, restore);
		return ht;
	} else {
		ht = php_parallel_copy_mem(source, sizeof(HashTable), 0);
		php_parallel_copy_context_insert(context, source, ht);
	}

	GC_SET_REFCOUNT(ht, 1);
	GC_DEL_FLAGS(ht, IS_ARRAY_IMMUTABLE);

	GC_TYPE_INFO(ht) = GC_ARRAY;

	ht->pDestructor = ZVAL_PTR_DTOR;

	if (ht->nNumUsed == 0) {
		HT_SET_DATA_ADDR(ht, &php_parallel_copy_uninitialized_bucket);
		php_parallel_copy_context_end(context, restore);
		return ht;
	}

#if PHP_VERSION_ID >= 80200
	HT_SET_DATA_ADDR(ht, emalloc(HT_IS_PACKED(ht) ? HT_PACKED_SIZE(ht) : HT_SIZE(ht)));
#else
	HT_SET_DATA_ADDR(ht, emalloc(HT_SIZE(ht)));
#endif
	memcpy(HT_GET_DATA_ADDR(ht), HT_GET_DATA_ADDR(source), HT_HASH_SIZE(ht->nTableMask));
#if PHP_VERSION_ID >= 80200
	if (HT_IS_PACKED(ht)) {
		zval *p = ht->arPacked, *q = source->arPacked, *p_end = p + ht->nNumUsed;
		for (; p < p_end; p++, q++) {
			*p = *q;
			if (Z_OPT_REFCOUNTED_P(p)) {
				PARALLEL_ZVAL_COPY(p, q, 0);
			}
		}
	} else
#endif
	    if (ht->u.flags & HASH_FLAG_STATIC_KEYS) {
		Bucket *p = ht->arData, *q = source->arData, *p_end = p + ht->nNumUsed;
		for (; p < p_end; p++, q++) {
			*p = *q;
			if (Z_OPT_REFCOUNTED(p->val)) {
				PARALLEL_ZVAL_COPY(&p->val, &p->val, 0);
			}
		}
	} else {
		Bucket *p = ht->arData, *q = source->arData, *p_end = p + ht->nNumUsed;
		for (; p < p_end; p++, q++) {
			if (Z_TYPE(q->val) == IS_UNDEF) {
				ZVAL_UNDEF(&p->val);
				continue;
			}

			p->val = q->val;
			p->h = q->h;
			if (q->key) {
				p->key = php_parallel_copy_string_ctor(q->key, 0);
			} else {
				p->key = NULL;
			}

			if (Z_OPT_REFCOUNTED(p->val)) {
				PARALLEL_ZVAL_COPY(&p->val, &p->val, 0);
			}
		}
	}

	php_parallel_copy_context_end(context, restore);
	return ht;
}

static void *php_parallel_copy_mem_persistent(void *source, zend_long size)
{
	return php_parallel_copy_mem(source, size, 1);
}

static zend_string *php_parallel_copy_string_persistent(zend_string *string)
{
	return php_parallel_copy_string_ctor(string, 1);
}

HashTable *php_parallel_copy_hash_ctor(HashTable *source, bool persistent)
{
	if (persistent) {
		return php_parallel_copy_hash_persistent_inline(source, php_parallel_copy_string_persistent,
		                                                php_parallel_copy_mem_persistent,
		                                                PHP_PARALLEL_COPY_STORAGE_PERSISTENT);
	}
	return php_parallel_copy_hash_thread(source);
}

HashTable *php_parallel_copy_hash_persistent(HashTable *source,
                                             zend_string *(*php_parallel_copy_string_func)(zend_string *),
                                             void *(*php_parallel_copy_memory_func)(void *source, zend_long size),
                                             php_parallel_copy_storage_t storage)
{
	return php_parallel_copy_hash_persistent_inline(source, php_parallel_copy_string_func,
	                                                php_parallel_copy_memory_func, storage);
}

void php_parallel_copy_hash_dtor(HashTable *table, bool persistent)
{
	if (GC_DELREF(table) == 0) {
		if (!persistent) {
			GC_REMOVE_FROM_BUFFER(table);
			GC_TYPE_INFO(table) =
#ifdef GC_WHITE
			    IS_NULL | (GC_WHITE << 16);
#else
			    IS_NULL;
#endif
		}

#if PHP_VERSION_ID >= 80200
		if (HT_IS_PACKED(table)) {
			zval *p = table->arPacked, *end = p + table->nNumUsed;
			while (p < end) {
				if (Z_OPT_REFCOUNTED_P(p)) {
					PARALLEL_ZVAL_DTOR(p);
				}
				p++;
			}
		} else
#endif
		    if (HT_HAS_STATIC_KEYS_ONLY(table)) {
			Bucket *p = table->arData, *end = p + table->nNumUsed;
			while (p < end) {
				if (Z_OPT_REFCOUNTED(p->val)) {
					PARALLEL_ZVAL_DTOR(&p->val);
				}
				p++;
			}
		} else {
			Bucket *p = table->arData, *end = p + table->nNumUsed;
			while (p < end) {
				if (Z_ISUNDEF(p->val)) {
					p++;
					continue;
				}

				if (p->key) {
					php_parallel_copy_string_dtor(p->key, GC_FLAGS(p->key) & IS_STR_PERSISTENT);
				}

				if (Z_OPT_REFCOUNTED(p->val)) {
					php_parallel_copy_zval_dtor(&p->val);
				}

				p++;
			}
		}

		if (HT_GET_DATA_ADDR(table) != (void *)&php_parallel_copy_uninitialized_bucket) {
			pefree(HT_GET_DATA_ADDR(table), persistent);
		}

		pefree(table, persistent);
	}
}

/* zend_closure.this_ptr is a zval up to PHP 8.5 and a zend_object* from 8.6 */
static zend_always_inline void php_parallel_copy_closure_this_ctor(zend_closure_t *closure, bool persistent)
{
#if PHP_VERSION_ID >= 80600
	if (closure->this_ptr) {
		zval zv;

		ZVAL_OBJ(&zv, closure->this_ptr);
		PARALLEL_ZVAL_COPY(&zv, &zv, persistent);

		closure->this_ptr = Z_TYPE(zv) == IS_OBJECT ? Z_OBJ(zv) : NULL;
	}
#else
	if (Z_TYPE(closure->this_ptr) == IS_OBJECT) {
		PARALLEL_ZVAL_COPY(&closure->this_ptr, &closure->this_ptr, persistent);
	}
#endif
}

static zend_always_inline void php_parallel_copy_closure_this_dtor(zend_closure_t *closure)
{
#if PHP_VERSION_ID >= 80600
	if (closure->this_ptr) {
		zval zv;

		ZVAL_OBJ(&zv, closure->this_ptr);
		PARALLEL_ZVAL_DTOR(&zv);
	}
#else
	if (Z_TYPE(closure->this_ptr) == IS_OBJECT) {
		PARALLEL_ZVAL_DTOR(&closure->this_ptr);
	}
#endif
}

static zend_always_inline zend_object *php_parallel_copy_closure_persistent(zend_object *source)
{
	zend_closure_t *closure = (zend_closure_t *)source;
	zend_closure_t *copy = (zend_closure_t *)php_parallel_copy_mem(source, sizeof(zend_closure_t), 1);

	php_parallel_cache_closure(&closure->func, &copy->func);

	GC_ADD_FLAGS(&copy->std, GC_IMMUTABLE);

	copy->func.common.fn_flags |= ZEND_ACC_CLOSURE;

	php_parallel_copy_closure_this_ctor(copy, 1);

	php_parallel_dependencies_store(&copy->func);

	return &copy->std;
}

void php_parallel_copy_closure_init_run_time_cache(zend_op_array *function)
{
	void *rtc;

	function->fn_flags |= ZEND_ACC_HEAP_RT_CACHE;
#if PHP_VERSION_ID >= 80200
	rtc = emalloc(function->cache_size);

	ZEND_MAP_PTR_INIT(function->run_time_cache, rtc);
#else
	rtc = emalloc(sizeof(void *) + function->cache_size);

	ZEND_MAP_PTR_INIT(function->run_time_cache, rtc);

	rtc = (char *)rtc + sizeof(void *);

	ZEND_MAP_PTR_SET(function->run_time_cache, rtc);
#endif

	memset(rtc, 0, function->cache_size);
}

static zend_always_inline zend_object *php_parallel_copy_closure_thread(zend_object *source)
{
	zend_closure_t   *copy = (zend_closure_t *)php_parallel_copy_mem(source, sizeof(zend_closure_t), 0);
	zend_class_entry *scope = copy->func.op_array.scope;
	zend_op_array    *function = (zend_op_array *)&copy->func;

	GC_DEL_FLAGS(&copy->std, GC_IMMUTABLE);

	zend_object_std_init(&copy->std, zend_ce_closure);

	if (copy->called_scope && copy->called_scope->type == ZEND_USER_CLASS) {
		copy->called_scope = php_parallel_copy_scope(copy->called_scope);
	}

	if (scope && scope->type == ZEND_USER_CLASS) {
		function->scope = php_parallel_copy_scope(scope);
	}

	if (function->static_variables) {
		function->static_variables = php_parallel_copy_hash_ctor(function->static_variables, 0);
	}

#if PHP_VERSION_ID >= 80200
	ZEND_MAP_PTR_INIT(function->static_variables_ptr, function->static_variables);
#else
	ZEND_MAP_PTR_INIT(function->static_variables_ptr, &function->static_variables);
#endif

	php_parallel_copy_closure_init_run_time_cache(function);

	php_parallel_copy_closure_this_ctor(copy, 0);

	php_parallel_dependencies_load((zend_function *)function);

	return &copy->std;
}

static zend_always_inline zend_object *php_parallel_copy_closure_ctor(zend_object *source, bool persistent)
{
	if (persistent) {
		return php_parallel_copy_closure_persistent(source);
	}

	return php_parallel_copy_closure_thread(source);
}

static zend_always_inline void php_parallel_copy_closure_dtor(zend_object *source, bool persistent)
{
	zend_closure_t *closure;

	if (!persistent) {
		OBJ_RELEASE(source);
		return;
	}

	closure = (zend_closure_t *)source;

	if (closure->func.op_array.static_variables) {
		php_parallel_copy_hash_dtor(closure->func.op_array.static_variables, 1);
	}

	php_parallel_copy_closure_this_dtor(closure);

	pefree(closure, 1);
}

static zend_always_inline zend_reference *php_parallel_copy_reference_persistent(zend_reference *source)
{
	zend_reference *reference = php_parallel_copy_mem(source, sizeof(zend_reference), 1);

	GC_SET_REFCOUNT(reference, 1);
	GC_ADD_FLAGS(reference, GC_IMMUTABLE);

	PARALLEL_ZVAL_COPY(&reference->val, &source->val, 1);

	return reference;
}

static zend_always_inline zend_reference *php_parallel_copy_reference_thread(zend_reference *source)
{
	zend_reference *reference = php_parallel_copy_mem(source, sizeof(zend_reference), 0);

	GC_DEL_FLAGS(reference, GC_IMMUTABLE);

	PARALLEL_ZVAL_COPY(&reference->val, &source->val, 0);

	return reference;
}

static zend_always_inline zend_reference *php_parallel_copy_reference_ctor(zend_reference *source, bool persistent)
{
	if (persistent) {
		return php_parallel_copy_reference_persistent(source);
	}
	return php_parallel_copy_reference_thread(source);
}

static zend_always_inline void php_parallel_copy_reference_dtor(zend_reference *source, bool persistent)
{
	if (GC_DELREF(source) == 0) {
		PARALLEL_ZVAL_DTOR(&source->val);
		pefree(source, persistent);
	}
}

static size_t                    _php_parallel_copy_channel_size = 0;

static zend_always_inline size_t php_parallel_copy_channel_size()
{
	if (_php_parallel_copy_channel_size == 0) {
		_php_parallel_copy_channel_size =
		    sizeof(php_parallel_channel_t) + zend_object_properties_size(php_parallel_channel_ce);
	}

	return _php_parallel_copy_channel_size;
}

static zend_always_inline zend_object *php_parallel_copy_channel_persistent(zend_object *source)
{
	php_parallel_channel_t *channel = php_parallel_channel_fetch(source),
	                       *dest = php_parallel_copy_mem(channel, php_parallel_copy_channel_size(), 1);

	GC_ADD_FLAGS(&dest->std, GC_IMMUTABLE);

	dest->link = php_parallel_link_copy(channel->link);

	return &dest->std;
}

static zend_always_inline zend_object *php_parallel_copy_channel_thread(zend_object *source)
{
	php_parallel_channel_t *channel = php_parallel_channel_fetch(source),
	                       *dest = php_parallel_copy_mem(channel, php_parallel_copy_channel_size(), 0);

	GC_DEL_FLAGS(&dest->std, GC_IMMUTABLE);

	zend_object_std_init(&dest->std, php_parallel_channel_ce);

	dest->std.handlers = &php_parallel_channel_handlers;

	dest->link = php_parallel_link_copy(channel->link);

	return &dest->std;
}

static zend_always_inline zend_object *php_parallel_copy_channel_ctor(zend_object *source, bool persistent)
{
	if (persistent) {
		return php_parallel_copy_channel_persistent(source);
	}
	return php_parallel_copy_channel_thread(source);
}

static zend_always_inline void php_parallel_copy_channel_dtor(zend_object *source, bool persistent)
{
	php_parallel_channel_t *channel = php_parallel_channel_fetch(source);

	if (!persistent) {
		OBJ_RELEASE(source);
		return;
	}

	php_parallel_link_destroy(channel->link);

	pefree(channel, persistent);
}

static size_t                    _php_parallel_copy_sync_size = 0;

static zend_always_inline size_t php_parallel_copy_sync_size()
{
	if (_php_parallel_copy_sync_size == 0) {
		_php_parallel_copy_sync_size =
		    sizeof(php_parallel_sync_object_t) + zend_object_properties_size(php_parallel_sync_ce);
	}

	return _php_parallel_copy_sync_size;
}

static zend_always_inline zend_object *php_parallel_copy_sync_persistent(zend_object *source)
{
	php_parallel_sync_object_t *object = php_parallel_sync_object_fetch(source),
	                           *dest = php_parallel_copy_mem(object, php_parallel_copy_sync_size(), 1);

	GC_ADD_FLAGS(&dest->std, GC_IMMUTABLE);

	dest->sync = php_parallel_sync_copy(object->sync);

	return &dest->std;
}

static zend_always_inline zend_object *php_parallel_copy_sync_thread(zend_object *source)
{
	php_parallel_sync_object_t *object = php_parallel_sync_object_fetch(source),
	                           *dest = php_parallel_copy_mem(object, php_parallel_copy_sync_size(), 0);

	GC_DEL_FLAGS(&dest->std, GC_IMMUTABLE);

	zend_object_std_init(&dest->std, dest->std.ce);
#if PHP_VERSION_ID >= 80300
	dest->std.handlers = source->handlers;
#endif

	dest->sync = php_parallel_sync_copy(object->sync);

	return &dest->std;
}

static zend_always_inline zend_object *php_parallel_copy_sync_ctor(zend_object *source, bool persistent)
{
	if (persistent) {
		return php_parallel_copy_sync_persistent(source);
	}
	return php_parallel_copy_sync_thread(source);
}

static zend_always_inline void php_parallel_copy_sync_dtor(zend_object *source, bool persistent)
{
	php_parallel_sync_object_t *object = php_parallel_sync_object_fetch(source);

	if (!persistent) {
		OBJ_RELEASE(source);
		return;
	}

	php_parallel_sync_release(object->sync);

	pefree(object, persistent);
}

/* the class entry of the sender is freed with its runtime, so keep what the receiver needs */
typedef struct _php_parallel_copy_object_t {
	zend_string *name;
	uint32_t     count;
	zend_object  std;
} php_parallel_copy_object_t;

static zend_always_inline php_parallel_copy_object_t *php_parallel_copy_object_fetch(zend_object *o)
{
	return (php_parallel_copy_object_t *)(((char *)o) - offsetof(php_parallel_copy_object_t, std));
}

static zend_always_inline zend_object *php_parallel_copy_object_persistent(zend_object *source)
{
	php_parallel_copy_object_t *copy;
	zend_object                *dest;
	zend_class_entry           *ce;

	if (source->ce->create_object) {
		ce = php_parallel_copy_object_unavailable_ce;
	} else {
		ce = source->ce;
	}

	php_parallel_copy_context_t *context, *restore;

	context = php_parallel_copy_context_start(PHP_PARALLEL_COPY_DIRECTION_PERSISTENT, &restore);

	if ((dest = php_parallel_copy_context_find(context, source))) {
		GC_ADDREF(dest);
		php_parallel_copy_context_end(context, restore);
		return dest;
	} else {
		copy = pemalloc(sizeof(php_parallel_copy_object_t) + zend_object_properties_size(ce), 1);
		dest = &copy->std;
		memcpy(dest, source, sizeof(zend_object) + zend_object_properties_size(ce));
		php_parallel_copy_context_insert(context, source, dest);
	}

	copy->name = php_parallel_copy_string_interned(ce->name);
	copy->count = ce->default_properties_count;

	GC_SET_REFCOUNT(dest, 1);
	GC_ADD_FLAGS(dest, GC_IMMUTABLE);

	dest->ce = php_parallel_copy_object_unavailable_ce;
	dest->handlers = zend_get_std_object_handlers();

	if (copy->count) {
		zval *property = source->properties_table, *slot = dest->properties_table, *end = property + copy->count;

		while (property < end) {
			PARALLEL_ZVAL_COPY(slot, property, 1);
			property++;
			slot++;
		}
	}

	if (dest->properties) {
		dest->properties = php_parallel_copy_hash_ctor(source->properties, 1);
	}

	php_parallel_copy_context_end(context, restore);
	return dest;
}

static zend_always_inline zend_object *php_parallel_copy_object_thread(zend_object *source)
{
	php_parallel_copy_object_t *copy = php_parallel_copy_object_fetch(source);
	zend_object                *dest;
	zend_class_entry           *ce = zend_lookup_class(copy->name);

	if (!ce) {
		ce = php_parallel_copy_type_unavailable_ce;
	}

	php_parallel_copy_context_t *context, *restore;

	context = php_parallel_copy_context_start(PHP_PARALLEL_COPY_DIRECTION_THREAD, &restore);

	if ((dest = php_parallel_copy_context_find(context, source))) {
		GC_ADDREF(dest);
		php_parallel_copy_context_end(context, restore);
		return dest;
	} else {
		dest = php_parallel_copy_mem(source, sizeof(zend_object) + zend_object_properties_size(ce), 0);
		php_parallel_copy_context_insert(context, source, dest);
	}

	if (ce == php_parallel_copy_object_unavailable_ce) {
		dest->ce = ce;
		dest->handlers = zend_get_std_object_handlers();
	}

	zend_object_std_init(dest, ce);

	GC_DEL_FLAGS(dest, GC_IMMUTABLE);

	if (ce->default_properties_count) {
		zval *property = source->properties_table, *slot = dest->properties_table, *end = property + copy->count;

		while (property < end) {
			PARALLEL_ZVAL_COPY(slot, property, 0);
			property++;
			slot++;
		}
	}

	if (source->properties) {
		dest->properties = php_parallel_copy_hash_ctor(source->properties, 0);
	}

	php_parallel_copy_context_end(context, restore);
	return dest;
}

static zend_always_inline zend_object *php_parallel_copy_object_ctor(zend_object *source, bool persistent)
{
	/* a Closure over an internal function has no op_array to copy, it takes
	 * the generic path and arrives as parallel\Runtime\Object\Unavailable */
	if (source->ce == zend_ce_closure && ((zend_closure_t *)source)->func.type == ZEND_USER_FUNCTION) {
		return php_parallel_copy_closure_ctor(source, persistent);
	}

	if (source->ce == php_parallel_channel_ce) {
		return php_parallel_copy_channel_ctor(source, persistent);
	}

	if (instanceof_function(source->ce, php_parallel_sync_ce)) {
		return php_parallel_copy_sync_ctor(source, persistent);
	}

	if (persistent) {
		return php_parallel_copy_object_persistent(source);
	}

	return php_parallel_copy_object_thread(source);
}

static zend_always_inline void php_parallel_copy_object_dtor(zend_object *source, bool persistent)
{
	if (source->ce == zend_ce_closure) {
		php_parallel_copy_closure_dtor(source, persistent);
		return;
	}

	if (source->ce == php_parallel_channel_ce) {
		php_parallel_copy_channel_dtor(source, persistent);
		return;
	}

	if (instanceof_function(source->ce, php_parallel_sync_ce)) {
		php_parallel_copy_sync_dtor(source, persistent);
		return;
	}

	if (!persistent) {
		OBJ_RELEASE(source);
		return;
	}

	if (GC_DELREF(source) == 0) {
		php_parallel_copy_object_t *copy = php_parallel_copy_object_fetch(source);

		if (copy->count) {
			zval *property = source->properties_table, *end = property + copy->count;

			while (property < end) {
				PARALLEL_ZVAL_DTOR(property);
				property++;
			}
		}

		if (source->properties) {
			php_parallel_copy_hash_dtor(source->properties, 1);
		}

		pefree(copy, 1);
	}
}

void php_parallel_copy_zval_ctor(zval *dest, zval *source, bool persistent)
{
	switch (Z_TYPE_P(source)) {
	case IS_NULL:
	case IS_TRUE:
	case IS_FALSE:
	case IS_LONG:
	case IS_DOUBLE:
	case IS_UNDEF:
		if (source != dest) {
			*dest = *source;
		}
		break;

	case IS_STRING:
		ZVAL_STR(dest, php_parallel_copy_string_ctor(Z_STR_P(source), persistent));
		break;

	case IS_ARRAY:
		ZVAL_ARR(dest, php_parallel_copy_hash_ctor(Z_ARRVAL_P(source), persistent));
		break;

	case IS_OBJECT: {
		zend_object *copy = php_parallel_copy_object_ctor(Z_OBJ_P(source), persistent);

		if (!copy) {
			ZVAL_NULL(dest);
		} else {
			ZVAL_OBJ(dest, copy);
		}
	} break;

	case IS_REFERENCE:
		ZVAL_REF(dest, php_parallel_copy_reference_ctor(Z_REF_P(source), persistent));
		break;

	case IS_RESOURCE: {
		zend_long fd = php_parallel_copy_resource_ctor(Z_RES_P(source), persistent);

		if (fd == -1) {
			ZVAL_NULL(dest);
		} else {
			ZVAL_LONG(dest, fd);
		}
	} break;

	default:
		ZVAL_BOOL(dest, zend_is_true(source));
	}
}

void php_parallel_copy_zval_dtor(zval *zv)
{
	switch (Z_TYPE_P(zv)) {
	case IS_ARRAY:
		php_parallel_copy_hash_dtor(Z_ARRVAL_P(zv), GC_FLAGS(Z_ARRVAL_P(zv)) & IS_ARRAY_IMMUTABLE);
		break;

	case IS_STRING:
		php_parallel_copy_string_dtor(Z_STR_P(zv), GC_FLAGS(Z_STR_P(zv)) & IS_STR_PERSISTENT);
		break;

	case IS_REFERENCE:
		php_parallel_copy_reference_dtor(Z_REF_P(zv), GC_FLAGS(Z_REF_P(zv)) & GC_IMMUTABLE);
		break;

	case IS_OBJECT:
		php_parallel_copy_object_dtor(Z_OBJ_P(zv), GC_FLAGS(Z_OBJ_P(zv)) & GC_IMMUTABLE);
		break;

	default:
		zval_ptr_dtor(zv);
	}
}

static void php_parallel_copy_zval_persistent(zval *dest, zval *source,
                                              zend_string *(*php_parallel_copy_string_func)(zend_string *),
                                              void *(*php_parallel_copy_memory_func)(void *source, zend_long size),
                                              php_parallel_copy_storage_t storage)
{
	if (Z_TYPE_P(source) == IS_ARRAY) {
		ZVAL_ARR(dest, php_parallel_copy_hash_persistent(Z_ARRVAL_P(source), php_parallel_copy_string_func,
		                                                 php_parallel_copy_memory_func, storage));
	} else if (Z_TYPE_P(source) == IS_REFERENCE) {
		ZVAL_REF(dest, php_parallel_copy_reference_persistent(Z_REF_P(source)));
	} else if (Z_TYPE_P(source) == IS_STRING) {
		ZVAL_STR(dest, php_parallel_copy_string_func(Z_STR_P(source)));
	} else {
		PARALLEL_ZVAL_COPY(dest, source, 1);
	}
}

zend_function *php_parallel_copy_function(const zend_function *function, bool persistent)
{
#if PHP_VERSION_ID < 80200
	if (persistent) {
		function = php_parallel_cache_function(function);

		php_parallel_dependencies_store(function);
	} else {
#else
	ZEND_ASSERT(!persistent);
	(void)persistent;
#endif
		php_parallel_dependencies_load(function);
#if PHP_VERSION_ID < 80200
	}
#endif

	return (zend_function *)function;
}

php_parallel_copy_context_t *php_parallel_copy_context_start(php_parallel_copy_direction_t direction,
                                                             php_parallel_copy_context_t **previous)
{

	if (PCG(context) && PCG(context)->direction == direction) {
		php_parallel_atomic_addref(&PCG(context)->refcount);
		return *previous = PCG(context);
	}

	*previous = PCG(context);

	PCG(context) = (php_parallel_copy_context_t *)pemalloc(sizeof(php_parallel_copy_context_t), 1);
	zend_hash_init(&PCG(context)->copied, 32, NULL, NULL, 1);
	PCG(context)->refcount = 1;
	PCG(context)->direction = direction;

	return PCG(context);
}

static zend_always_inline zend_ulong php_parallel_copy_context_key(void *address)
{
	/* Mix higher bits into the aligned low bits without losing pointer identity. */
	zend_ulong key = (zend_ulong)address;

	return key ^ (key >> 8);
}

void *php_parallel_copy_context_find(php_parallel_copy_context_t *context, void *address)
{
	return zend_hash_index_find_ptr(&context->copied, php_parallel_copy_context_key(address));
}

void php_parallel_copy_context_insert(php_parallel_copy_context_t *context, void *address, void *assigned)
{
	zend_hash_index_update_ptr(&context->copied, php_parallel_copy_context_key(address), assigned);
}

void php_parallel_copy_context_end(php_parallel_copy_context_t *context, php_parallel_copy_context_t *previous)
{

	if (php_parallel_atomic_delref(&context->refcount) == 0) {
		zend_hash_destroy(&context->copied);
		pefree(context, 1);
	}

	PCG(context) = previous;
}

PHP_RINIT_FUNCTION(PARALLEL_COPY)
{
	zend_hash_init(&PCG(scope), 32, NULL, NULL, 0);

	PHP_RINIT(PARALLEL_CHECK)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_RINIT(PARALLEL_DEPENDENCIES)(INIT_FUNC_ARGS_PASSTHRU);

	object_init_ex(&PCG(unavailable), php_parallel_copy_object_unavailable_ce);

	PCG(context) = NULL;

	return SUCCESS;
}

PHP_RSHUTDOWN_FUNCTION(PARALLEL_COPY)
{
	zend_hash_destroy(&PCG(scope));

	PHP_RSHUTDOWN(PARALLEL_DEPENDENCIES)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_RSHUTDOWN(PARALLEL_CHECK)(INIT_FUNC_ARGS_PASSTHRU);

	zval_ptr_dtor(&PCG(unavailable));

	return SUCCESS;
}

PHP_MINIT_FUNCTION(PARALLEL_COPY_STRINGS)
{
	zend_hash_init(&PCS(overflow), 32, NULL, php_parallel_copy_string_free, 1);

	PCS(slots) = (atomic_uintptr_t *)calloc(PARALLEL_STRING_SLOTS, sizeof(atomic_uintptr_t));
	PCS(count) = 0;
	atomic_init(&PCS(full), PCS(slots) ? 0 : 1);

	return SUCCESS;
}

PHP_MINIT_FUNCTION(PARALLEL_COPY)
{
	zend_class_entry ce;

	INIT_NS_CLASS_ENTRY(ce, "parallel\\Runtime\\Type", "Unavailable", NULL);

	php_parallel_copy_type_unavailable_ce = zend_register_internal_class(&ce);

	INIT_NS_CLASS_ENTRY(ce, "parallel\\Runtime\\Object", "Unavailable", NULL);

	php_parallel_copy_object_unavailable_ce = zend_register_internal_class(&ce);

	PHP_MINIT(PARALLEL_DEPENDENCIES)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_MINIT(PARALLEL_CACHE)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_MINIT(PARALLEL_COPY_STRINGS)(INIT_FUNC_ARGS_PASSTHRU);

	return SUCCESS;
}

static PHP_MSHUTDOWN_FUNCTION(PARALLEL_COPY_STRINGS)
{
	if (PCS(slots)) {
		for (uint32_t i = 0; i < PARALLEL_STRING_SLOTS; i++) {
			free((void *)atomic_load_explicit(&PCS(slots)[i], memory_order_relaxed));
		}

		free(PCS(slots));
		PCS(slots) = NULL;
	}

	PCS(count) = 0;
	zend_hash_destroy(&PCS(overflow));

	return SUCCESS;
}

PHP_MSHUTDOWN_FUNCTION(PARALLEL_COPY)
{
	PHP_MSHUTDOWN(PARALLEL_CACHE)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_MSHUTDOWN(PARALLEL_DEPENDENCIES)(INIT_FUNC_ARGS_PASSTHRU);
	PHP_MSHUTDOWN(PARALLEL_COPY_STRINGS)(INIT_FUNC_ARGS_PASSTHRU);

	return SUCCESS;
}
#endif
