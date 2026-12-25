/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Widevine for the browser's Encrypted Media Extensions (VitaSurf).
 *
 * The module is still the user's file, loaded as it is through elf_arm.c.
 * A service thread owns every call that enters it: the module is loaded and
 * initialised there once, each MediaKeys is a CDM instance made there, and
 * sessions, licence exchanges and Decrypt() calls are tasks on that thread.
 * The page's thread waits for each task's answer while the service thread
 * keeps running the module's timers and callbacks.
 */

#include <errno.h>
#include <new>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#if defined(__arm__)
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <dlfcn.h>
#endif

#include "cdm_eme.h"
extern "C" {
#include "cdm_log.h"
#if defined(__arm__)
#include "elf_arm.h"
#include "glibc_shim.h"
#endif
}
#include "api/content_decryption_module.h"

#define WIDEVINE_MODULE_PATH "ux0:data/VitaSurf/cdm/libwidevinecdm.so"
#define WIDEVINE_STORE_PATH  "ux0:data/VitaSurf/cdm/store"

namespace {

/* ---- time ------------------------------------------------------------- */

int64_t now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

double wall_seconds(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (double)tv.tv_sec + tv.tv_usec / 1e6;
}

/* ---- locks and waits -------------------------------------------------- */

/*
 * The page's main thread catches the CDM's callbacks and waits; the media
 * thread, which decrypted frames are handed to, is a Vita kernel thread
 * with no newlib pthread record, so it cannot call pthread mutexes or
 * condition variables.  The kernel's light-weight mutex and condition
 * work on either thread.
 */
struct EmeLock {
#if defined(__arm__)
	SceKernelLwMutexWork m;
	SceKernelLwCondWork c;
	bool made;
#else
	pthread_mutex_t m;
	pthread_cond_t c;
#endif
};

bool eme_lock_init(EmeLock *l)
{
#if defined(__arm__)
	l->made = sceKernelCreateLwMutex(&l->m, "vitasurf_cdm", 0, 0,
					 NULL) >= 0;
	if (!l->made)
		return false;
	if (sceKernelCreateLwCond(&l->c, "vitasurf_cdm", 0, &l->m, NULL) < 0) {
		sceKernelDeleteLwMutex(&l->m);
		l->made = false;
		return false;
	}
	return true;
#else
	if (pthread_mutex_init(&l->m, NULL) != 0)
		return false;
	if (pthread_cond_init(&l->c, NULL) != 0) {
		pthread_mutex_destroy(&l->m);
		return false;
	}
	return true;
#endif
}

void eme_lock(EmeLock *l)
{
#if defined(__arm__)
	sceKernelLockLwMutex(&l->m, 1, NULL);
#else
	pthread_mutex_lock(&l->m);
#endif
}

void eme_unlock(EmeLock *l)
{
#if defined(__arm__)
	sceKernelUnlockLwMutex(&l->m, 1);
#else
	pthread_mutex_unlock(&l->m);
#endif
}

void eme_wake(EmeLock *l)
{
#if defined(__arm__)
	sceKernelSignalLwCondAll(&l->c);
#else
	pthread_cond_broadcast(&l->c);
#endif
}

/* called with the lock held; returns with it held again */
void wait_until(EmeLock *l, int64_t deadline)
{
#if defined(__arm__)
	int64_t wait = deadline - now_ms();
	unsigned int us;

	if (wait > 200)
		wait = 200;
	if (wait < 1)
		wait = 1;
	us = (unsigned int)(wait * 1000);
	sceKernelWaitLwCond(&l->c, &us);
#else
	int64_t wait = deadline - now_ms();
	struct timespec ts;
	struct timeval tv;
	int64_t ns;

	if (wait > 200)
		wait = 200;
	if (wait < 1)
		wait = 1;
	gettimeofday(&tv, NULL);
	ns = (int64_t)tv.tv_usec * 1000 + wait * 1000000;
	ts.tv_sec = tv.tv_sec + (time_t)(ns / 1000000000);
	ts.tv_nsec = (long)(ns % 1000000000);
	pthread_cond_timedwait(&l->c, &l->m, &ts);
#endif
}

/* ---- the module ------------------------------------------------------- */

typedef void (*init_module_fn)();
typedef void (*deinit_module_fn)();
typedef void *(*create_instance_fn)(int, const char *, uint32_t,
				    GetCdmHostFunc, void *);
typedef const char *(*version_fn)();

struct EmeModule {
#if defined(__arm__)
	struct elf_module *elf;
#else
	void *dl;
#endif
	init_module_fn init;
	deinit_module_fn deinit;
	create_instance_fn create;
	version_fn version;
};

bool module_open(EmeModule *m, const char *path)
{
	char err[160];

#if defined(__arm__)
	m->elf = elf_load(path, glibc_shim_resolve, NULL, err, sizeof(err));
	if (m->elf == NULL) {
		cdm_log("cdm: %s was not loaded: %s", path, err);
		return false;
	}
#define SYM(n) elf_symbol(m->elf, n)
#else
	m->dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (m->dl == NULL) {
		cdm_log("cdm: %s was not loaded: %s", path, dlerror());
		return false;
	}
#define SYM(n) dlsym(m->dl, n)
#endif
	m->init = (init_module_fn)SYM("InitializeCdmModule_4");
	m->deinit = (deinit_module_fn)SYM("DeinitializeCdmModule");
	m->create = (create_instance_fn)SYM("CreateCdmInstance");
	m->version = (version_fn)SYM("GetCdmVersion");
#undef SYM
	cdm_log("cdm: Widevine entry points: InitializeCdmModule_4 %s, "
		"CreateCdmInstance %s, GetCdmVersion %s, "
		"DeinitializeCdmModule %s", m->init ? "had" : "missing",
		m->create ? "had" : "missing", m->version ? "had" : "missing",
		m->deinit ? "had" : "missing");
	return m->create != NULL;
}

/* ---- buffers ---------------------------------------------------------- */

class HostBuffer : public cdm::Buffer {
public:
	explicit HostBuffer(uint32_t cap) : data_((uint8_t *)malloc(cap ? cap : 1)),
		cap_(cap), size_(0) {}
	void Destroy() override { this->~HostBuffer(); free(this); }
	uint32_t Capacity() const override { return cap_; }
	uint8_t *Data() override { return data_; }
	void SetSize(uint32_t size) override { size_ = size <= cap_ ? size : cap_; }
	uint32_t Size() const override { return size_; }
	bool ok() const { return data_ != NULL; }
private:
	~HostBuffer() override { free(data_); }
	uint8_t *data_;
	uint32_t cap_, size_;
};

class Block : public cdm::DecryptedBlock {
public:
	Block() : buf_(NULL), ts_(0) {}
	~Block() override { if (buf_) buf_->Destroy(); }
	void SetDecryptedBuffer(cdm::Buffer *b) override { buf_ = b; }
	cdm::Buffer *DecryptedBuffer() override { return buf_; }
	void SetTimestamp(int64_t t) override { ts_ = t; }
	int64_t Timestamp() const override { return ts_; }
private:
	cdm::Buffer *buf_;
	int64_t ts_;
};

/* ---- state ------------------------------------------------------------ */

struct EmeService;
struct EmeInstance;
struct EmeSession;
struct EmeWait;

struct EmeKey {
	uint8_t *kid;
	uint32_t kid_len;
	uint32_t status;
};

struct EmeMessage {
	uint8_t *data;
	uint32_t len;
	uint32_t type;
	EmeMessage *next;
};

struct EmeSession {
	EmeInstance *inst;
	char *id;
	uint32_t id_len;
	EmeMessage *msg_head, *msg_tail;
	uint32_t n_msgs;
	EmeKey *keys;
	uint32_t n_keys;
	uint32_t keys_gen;	/* counts OnSessionKeysChange calls */
	bool closed;
	EmeSession *next;
};

enum { EME_WAIT_GENERATE = 1, EME_WAIT_UPDATE, EME_WAIT_CLOSE };

struct EmeWait {
	EmeWait *next;
	EmeInstance *inst;
	uint32_t promise_id;
	int kind;
	bool got_session, resolved, rejected;
	char sid[256];
	uint32_t sid_len;
	uint32_t exception, system_code;
	char error[160];
};

struct EmeInstance {
	EmeService *svc;
	int handle;
	cdm::ContentDecryptionModule_11 *cdm;
	void *host10, *host11;
	int cdm_version;
	bool init_done, init_ok;
	EmeSession *sessions;
	EmeWait *waits;
	uint32_t next_promise;
	EmeInstance *next;
};

struct EmeTask {
	EmeTask *next;
	int64_t due;
	void (*fn)(void *);
	void *arg;
};

struct EmeService {
	EmeModule module;
	pthread_t thread;
	EmeLock lock;
	EmeTask *tasks;
	EmeInstance *instances;
	int next_handle;
	bool ready, failed;
};

EmeService *eme_service;

/* ---- task loop -------------------------------------------------------- */

void post_task(EmeService *s, void (*fn)(void *), void *arg, int64_t due)
{
	EmeTask *t = (EmeTask *)malloc(sizeof(*t));
	EmeTask **at;

	if (t == NULL) {
		return;
	}
	t->fn = fn;
	t->arg = arg;
	t->due = due;
	eme_lock(&s->lock);
	for (at = &s->tasks; *at != NULL && (*at)->due <= due;
	     at = &(*at)->next)
		;
	t->next = *at;
	*at = t;
	eme_wake(&s->lock);
	eme_unlock(&s->lock);
}

/* ---- sessions and waits (service lock held by callers) ---------------- */

void free_keys(EmeKey *keys, uint32_t n)
{
	uint32_t i;

	if (keys == NULL) {
		return;
	}
	for (i = 0; i < n; i++) {
		free(keys[i].kid);
	}
	free(keys);
}

void free_messages(EmeMessage *m)
{
	while (m != NULL) {
		EmeMessage *n = m->next;

		free(m->data);
		free(m);
		m = n;
	}
}

EmeSession *find_session_locked(EmeInstance *inst, const char *sid,
				uint32_t sid_len, bool create)
{
	EmeSession *s;

	for (s = inst->sessions; s != NULL; s = s->next) {
		if (s->id_len == sid_len &&
		    (sid_len == 0 || memcmp(s->id, sid, sid_len) == 0)) {
			return s;
		}
	}
	if (!create) {
		return NULL;
	}
	s = (EmeSession *)calloc(1, sizeof(*s));
	if (s == NULL) {
		return NULL;
	}
	s->inst = inst;
	s->id_len = sid_len;
	s->id = (char *)malloc(sid_len + 1);
	if (s->id == NULL) {
		free(s);
		return NULL;
	}
	if (sid_len != 0) {
		memcpy(s->id, sid, sid_len);
	}
	s->id[sid_len] = '\0';
	s->next = inst->sessions;
	inst->sessions = s;
	return s;
}

EmeWait *find_wait_locked(EmeInstance *inst, uint32_t promise_id)
{
	EmeWait *w;

	for (w = inst->waits; w != NULL; w = w->next) {
		if (w->promise_id == promise_id) {
			return w;
		}
	}
	return NULL;
}

/* ---- Production Host_10 / Host_11 ------------------------------------- */

void post_simple(EmeInstance *inst, int what);
void host_set_timer(EmeInstance *inst, int64_t delay_ms, void *context);

class EmeHost10;
class EmeHost11;

class EmeFile : public cdm::FileIO {
public:
	EmeFile(EmeService *svc, cdm::FileIOClient *client) :
		svc_(svc), client_(client), path_{0}, open_(false), data_(NULL),
		size_(0), status_(cdm::FileIOClient::Status::kError) {}
	void Open(const char *name, uint32_t size) override;
	void Read() override;
	void Write(const uint8_t *data, uint32_t size) override;
	void Close() override { this->~EmeFile(); free(this); }
	EmeService *svc_;
	cdm::FileIOClient *client_;
	char path_[300];
	bool open_;
	uint8_t *data_;
	uint32_t size_;
	cdm::FileIOClient::Status status_;
};

struct FileOpenArg {
	EmeFile *file;
	cdm::FileIOClient::Status status;
};
struct FileReadArg {
	EmeFile *file;
	uint8_t *data;
	uint32_t size;
	cdm::FileIOClient::Status status;
};
struct FileWriteArg {
	EmeFile *file;
	cdm::FileIOClient::Status status;
};

void file_open_done(void *p)
{
	FileOpenArg *a = (FileOpenArg *)p;
	a->file->client_->OnOpenComplete(a->status);
	free(a);
}
void file_read_done(void *p)
{
	FileReadArg *a = (FileReadArg *)p;
	a->file->client_->OnReadComplete(a->status, a->data, a->size);
	free(a->data);
	free(a);
}
void file_write_done(void *p)
{
	FileWriteArg *a = (FileWriteArg *)p;
	a->file->client_->OnWriteComplete(a->status);
	free(a);
}

void EmeFile::Open(const char *name, uint32_t size)
{
	char n[96];
	unsigned int i, k = 0;
	FileOpenArg *a;

	for (i = 0; i < size && k + 1 < sizeof(n); i++) {
		char ch = name[i];

		n[k++] = (ch == '/' || ch == '\\' || ch == ':') ? '_' : ch;
	}
	n[k] = '\0';
	if (k == 0 || n[0] == '.') {
		status_ = cdm::FileIOClient::Status::kError;
	} else {
		snprintf(path_, sizeof(path_), "%s/%s", WIDEVINE_STORE_PATH, n);
		open_ = true;
		status_ = cdm::FileIOClient::Status::kSuccess;
	}
	cdm_log("cdm: Widevine opened its file %s", k ? n : "(no name)");
	a = (FileOpenArg *)malloc(sizeof(*a));
	if (a != NULL) {
		a->file = this;
		a->status = status_;
		post_task(svc_, file_open_done, a, 0);
	}
}

void EmeFile::Read()
{
	FILE *fp = open_ ? fopen(path_, "rb") : NULL;
	FileReadArg *a;

	data_ = NULL;
	size_ = 0;
	status_ = open_ ? cdm::FileIOClient::Status::kSuccess :
		cdm::FileIOClient::Status::kError;
	if (fp != NULL) {
		long len;

		fseek(fp, 0, SEEK_END);
		len = ftell(fp);
		fseek(fp, 0, SEEK_SET);
		if (len > 0 && len < (16 << 20)) {
			data_ = (uint8_t *)malloc((size_t)len);
			if (data_ != NULL &&
			    fread(data_, 1, (size_t)len, fp) == (size_t)len) {
				size_ = (uint32_t)len;
			}
		}
		fclose(fp);
	}
	cdm_log("cdm: Widevine read its file: %u bytes",
		(unsigned int)size_);
	a = (FileReadArg *)malloc(sizeof(*a));
	if (a != NULL) {
		a->file = this;
		a->data = data_;
		a->size = size_;
		a->status = status_;
		data_ = NULL;
		post_task(svc_, file_read_done, a, 0);
	}
}

void EmeFile::Write(const uint8_t *data, uint32_t size)
{
	FileWriteArg *a;

	status_ = cdm::FileIOClient::Status::kError;
	if (open_) {
		char tmp[320];
		FILE *fp;

		snprintf(tmp, sizeof(tmp), "%s.new", path_);
		if (size == 0) {
			remove(path_);
			status_ = cdm::FileIOClient::Status::kSuccess;
		} else if ((fp = fopen(tmp, "wb")) != NULL) {
			bool ok = fwrite(data, 1, size, fp) == size;

			fclose(fp);
			remove(path_);
			if (ok && rename(tmp, path_) == 0) {
				status_ = cdm::FileIOClient::Status::kSuccess;
			}
		}
	}
	cdm_log("cdm: Widevine wrote its file: %u bytes, %s",
		(unsigned int)size,
		status_ == cdm::FileIOClient::Status::kSuccess ? "kept" :
		"failed");
	a = (FileWriteArg *)malloc(sizeof(*a));
	if (a != NULL) {
		a->file = this;
		a->status = status_;
		post_task(svc_, file_write_done, a, 0);
	}
}

#define EME_HOST_METHODS                                                     \
	cdm::Buffer *Allocate(uint32_t capacity) override {                  \
		void *p = malloc(sizeof(HostBuffer));                        \
		HostBuffer *b;                                               \
		if (p == NULL)                                               \
			return NULL;                                         \
		b = new (p) HostBuffer(capacity);                            \
		if (!b->ok()) {                                              \
			b->Destroy();                                        \
			return NULL;                                         \
		}                                                            \
		return b;                                                    \
	}                                                                    \
	void SetTimer(int64_t delay_ms, void *context) override {           \
		host_set_timer(inst_, delay_ms, context);                    \
	}                                                                    \
	cdm::Time GetCurrentWallTime() override {                           \
		return wall_seconds();                                       \
	}                                                                    \
	void OnInitialized(bool success) override {                         \
		eme_lock(&inst_->svc->lock);                       \
		inst_->init_done = true;                                     \
		inst_->init_ok = success;                                    \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine instance %s",                         \
			success ? "is initialised" : "refused to initialise"); \
	}                                                                    \
	void OnResolveKeyStatusPromise(uint32_t id,                          \
				       cdm::KeyStatus status) override {     \
		cdm_log("cdm: Widevine key status promise %u: %u",           \
			(unsigned)id, (unsigned)status);                     \
	}                                                                    \
	void OnResolveNewSessionPromise(uint32_t id, const char *sid,        \
					uint32_t n) override {               \
		eme_lock(&inst_->svc->lock);                       \
		EmeWait *w = find_wait_locked(inst_, id);                    \
		if (w != NULL && w->kind == EME_WAIT_GENERATE) {             \
			uint32_t k = n < sizeof(w->sid) - 1 ? n :            \
				(uint32_t)sizeof(w->sid) - 1;                \
			if (sid != NULL)                                     \
				memcpy(w->sid, sid, k);                      \
			w->sid[k] = '\0';                                    \
			w->sid_len = k;                                      \
			w->got_session = true;                               \
			find_session_locked(inst_, sid, n, true);            \
			cdm_log("cdm: Widevine made a session (%u characters)", \
				(unsigned)n);                                \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
	}                                                                    \
	void OnResolvePromise(uint32_t id) override {                       \
		eme_lock(&inst_->svc->lock);                       \
		EmeWait *w = find_wait_locked(inst_, id);                    \
		if (w != NULL)                                               \
			w->resolved = true;                                  \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
	}                                                                    \
	void OnRejectPromise(uint32_t id, cdm::Exception e,                  \
			     uint32_t code, const char *msg,                 \
			     uint32_t n) override {                          \
		eme_lock(&inst_->svc->lock);                       \
		EmeWait *w = find_wait_locked(inst_, id);                    \
		if (w != NULL) {                                             \
			uint32_t k = n < sizeof(w->error) - 1 ? n :          \
				(uint32_t)sizeof(w->error) - 1;              \
			w->rejected = true;                                  \
			w->exception = (uint32_t)e;                          \
			w->system_code = code;                               \
			if (msg != NULL && k != 0)                           \
				memcpy(w->error, msg, k);                    \
			w->error[k] = '\0';                                  \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine promise %u rejected: %u, code %u",    \
			(unsigned)id, (unsigned)e, (unsigned)code);          \
	}                                                                    \
	void OnSessionMessage(const char *sid, uint32_t sn,                  \
			      cdm::MessageType type, const char *msg,        \
			      uint32_t n) override {                         \
		eme_lock(&inst_->svc->lock);                       \
		EmeSession *sess = find_session_locked(inst_, sid, sn, true); \
		if (sess != NULL && n <= (4u << 20)) {                       \
			EmeMessage *m = (EmeMessage *)calloc(1, sizeof(*m)); \
			if (m != NULL) {                                     \
				m->data = (uint8_t *)malloc(n ? n : 1);      \
				if (m->data != NULL) {                       \
					if (n != 0)                          \
						memcpy(m->data, msg, n);     \
					m->len = n;                          \
					m->type = (uint32_t)type;            \
					if (sess->msg_tail != NULL)          \
						sess->msg_tail->next = m;    \
					else                                 \
						sess->msg_head = m;          \
					sess->msg_tail = m;                  \
					sess->n_msgs++;                      \
				} else {                                     \
					free(m);                             \
				}                                            \
			}                                                    \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine session sent message type %u, %u bytes", \
			(unsigned)type, (unsigned)n);                        \
	}                                                                    \
	void OnSessionKeysChange(const char *sid, uint32_t sn,               \
				 bool more, const cdm::KeyInformation *keys, \
				 uint32_t count) override {                  \
		eme_lock(&inst_->svc->lock);                       \
		EmeSession *sess = find_session_locked(inst_, sid, sn, true); \
		uint32_t usable = 0;                                         \
		if (sess != NULL) {                                          \
			free_keys(sess->keys, sess->n_keys);                 \
			sess->keys = NULL;                                   \
			sess->n_keys = 0;                                    \
			if (count > 0 && keys != NULL) {                     \
				uint32_t n = count > 64 ? 64 : count;        \
				uint32_t i;                                  \
				sess->keys = (EmeKey *)calloc(n, sizeof(*sess->keys)); \
				if (sess->keys != NULL) {                    \
					for (i = 0; i < n; i++) {            \
						uint32_t kl = keys[i].key_id_size; \
						if (kl > 64)                 \
							kl = 64;             \
						sess->keys[sess->n_keys].kid = (uint8_t *)malloc(kl ? kl : 1); \
						if (sess->keys[sess->n_keys].kid == NULL) \
							break;               \
						if (kl != 0 && keys[i].key_id != NULL) \
							memcpy(sess->keys[sess->n_keys].kid, keys[i].key_id, kl); \
						sess->keys[sess->n_keys].kid_len = kl; \
						sess->keys[sess->n_keys].status = (uint32_t)keys[i].status; \
						if (keys[i].status == cdm::kUsable) \
							usable++;            \
						sess->n_keys++;              \
					}                                    \
				}                                            \
			}                                                    \
		}                                                            \
		if (sess != NULL)                                            \
			sess->keys_gen++;                                    \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine session has %u keys, %u usable",      \
			(unsigned)count, (unsigned)usable);                  \
		(void)more;                                                  \
	}                                                                    \
	void OnExpirationChange(const char *sid, uint32_t sn,                \
				cdm::Time t) override {                      \
		(void)sid; (void)sn; (void)t;                               \
	}                                                                    \
	void OnSessionClosed(const char *sid, uint32_t sn) override {        \
		eme_lock(&inst_->svc->lock);                       \
		EmeSession *sess = find_session_locked(inst_, sid, sn, false); \
		if (sess != NULL)                                            \
			sess->closed = true;                                 \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine closed a session (%u characters)",    \
			(unsigned)sn);                                       \
	}                                                                    \
	void SendPlatformChallenge(const char *sv, uint32_t svn,             \
				   const char *ch, uint32_t chn) override {  \
		(void)sv; (void)svn; (void)ch;                               \
		cdm_log("cdm: Widevine asked for a platform challenge (%u bytes), " \
			"which this platform does not answer",               \
			(unsigned)chn);                                      \
		post_simple(inst_, 1);                                       \
	}                                                                    \
	void EnableOutputProtection(uint32_t mask) override {               \
		cdm_log("cdm: Widevine asked for output protection 0x%x",    \
			(unsigned)mask);                                     \
	}                                                                    \
	void QueryOutputProtectionStatus() override {                       \
		post_simple(inst_, 2);                                       \
	}                                                                    \
	void OnDeferredInitializationDone(cdm::StreamType t,                 \
					  cdm::Status s) override {          \
		(void)t; (void)s;                                            \
	}                                                                    \
	cdm::FileIO *CreateFileIO(cdm::FileIOClient *client) override {      \
		void *p = malloc(sizeof(EmeFile));                           \
		return p ? new (p) EmeFile(inst_->svc, client) : NULL;       \
	}                                                                    \
	void RequestStorageId(uint32_t version) override {                   \
		(void)version;                                               \
		post_simple(inst_, 3);                                       \
	}

class EmeHost10 : public cdm::Host_10 {
public:
	explicit EmeHost10(EmeInstance *i) : inst_(i) {}
	EME_HOST_METHODS
private:
	EmeInstance *inst_;
};

class EmeHost11 : public cdm::Host_11 {
public:
	explicit EmeHost11(EmeInstance *i) : inst_(i) {}
	EME_HOST_METHODS
	void ReportMetrics(cdm::MetricName name, uint64_t value) override {
		(void)name;
		(void)value;
	}
private:
	EmeInstance *inst_;
};

struct SimpleArg {
	EmeInstance *inst;
	int what;
};
struct TimerArg {
	EmeInstance *inst;
	void *ctx;
};

void simple_done(void *p)
{
	SimpleArg *a = (SimpleArg *)p;
	EmeInstance *inst = a->inst;

	if (inst->cdm != NULL) {
		if (a->what == 1) {
			cdm::PlatformChallengeResponse r;

			memset(&r, 0, sizeof(r));
			inst->cdm->OnPlatformChallengeResponse(r);
		} else if (a->what == 2) {
			inst->cdm->OnQueryOutputProtectionStatus(
				cdm::kQuerySucceeded, cdm::kLinkTypeInternal,
				cdm::kProtectionNone);
		} else if (a->what == 3) {
			inst->cdm->OnStorageId(0, NULL, 0);
		}
	}
	free(a);
}

void post_simple(EmeInstance *inst, int what)
{
	SimpleArg *a = (SimpleArg *)malloc(sizeof(*a));

	if (a == NULL)
		return;
	a->inst = inst;
	a->what = what;
	post_task(inst->svc, simple_done, a, 0);
}

void timer_done(void *p)
{
	TimerArg *a = (TimerArg *)p;

	if (a->inst->cdm != NULL)
		a->inst->cdm->TimerExpired(a->ctx);
	free(a);
}

void host_set_timer(EmeInstance *inst, int64_t delay_ms, void *context)
{
	TimerArg *a = (TimerArg *)malloc(sizeof(*a));

	if (a == NULL)
		return;
	a->inst = inst;
	a->ctx = context;
	post_task(inst->svc, timer_done, a,
		  now_ms() + (delay_ms > 0 ? delay_ms : 0));
}

void *get_host(int version, void *user)
{
	EmeInstance *inst = (EmeInstance *)user;

	if (version == 11) {
		if (inst->host11 == NULL) {
			void *p = malloc(sizeof(EmeHost11));

			inst->host11 = p ? new (p) EmeHost11(inst) : NULL;
		}
		return inst->host11;
	}
	if (version == 10) {
		if (inst->host10 == NULL) {
			void *p = malloc(sizeof(EmeHost10));

			inst->host10 = p ? new (p) EmeHost10(inst) : NULL;
		}
		return inst->host10;
	}
	return NULL;
}

/* ---- service thread --------------------------------------------------- */

void *service_main(void *arg)
{
	EmeService *s = (EmeService *)arg;

#if defined(__arm__)
	elf_thread_enter();
	sceKernelDelayThread(10000);
#endif
	mkdir("ux0:data/VitaSurf/cdm", 0777);
	mkdir(WIDEVINE_STORE_PATH, 0777);
	if (!module_open(&s->module, WIDEVINE_MODULE_PATH)) {
		eme_lock(&s->lock);
		s->failed = true;
		eme_wake(&s->lock);
		eme_unlock(&s->lock);
		return NULL;
	}
	if (s->module.init) {
		cdm_log("cdm: calling InitializeCdmModule_4");
		s->module.init();
	}
	if (s->module.version) {
		cdm_log("cdm: Widevine version %s", s->module.version());
	}
	eme_lock(&s->lock);
	s->ready = true;
	eme_wake(&s->lock);
	eme_unlock(&s->lock);
	for (;;) {
		EmeTask *t;
		int64_t now;

		eme_lock(&s->lock);
		t = s->tasks;
		if (t == NULL) {
			wait_until(&s->lock, now_ms() + 1000);
			eme_unlock(&s->lock);
			continue;
		}
		now = now_ms();
		if (t->due > now) {
			int64_t until = now + 200;

			if (t->due < until)
				until = t->due;
			wait_until(&s->lock, until);
			eme_unlock(&s->lock);
			continue;
		}
		s->tasks = t->next;
		eme_unlock(&s->lock);
		t->fn(t->arg);
		free(t);
	}
	return NULL;
}

EmeService *get_service(void)
{
	EmeService *s;
	pthread_t th;
	pthread_attr_t attr;
	int r;

	if (eme_service != NULL) {
		if (eme_service->ready)
			return eme_service;
		if (!eme_service->failed)
			return NULL;
		return NULL;
	}
	s = (EmeService *)calloc(1, sizeof(*s));
	if (s == NULL)
		return NULL;
	if (!eme_lock_init(&s->lock)) {
		free(s);
		return NULL;
	}
	eme_service = s;
	/* the module's own code runs on this stack, as it did in the test:
	 * a 2 MB stack is what this system spares for it */
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 2u << 20);
	r = pthread_create(&th, &attr, service_main, s);
	pthread_attr_destroy(&attr);
	if (r != 0) {
		s->failed = true;
		return NULL;
	}
	pthread_detach(th);
	eme_lock(&s->lock);
	while (!s->ready && !s->failed)
		wait_until(&s->lock, now_ms() + 60000);
	eme_unlock(&s->lock);
	return s->ready ? s : NULL;
}

EmeInstance *find_instance(EmeService *s, int mk)
{
	EmeInstance *inst;

	eme_lock(&s->lock);
	for (inst = s->instances; inst != NULL; inst = inst->next) {
		if (inst->handle == mk)
			break;
	}
	eme_unlock(&s->lock);
	return inst;
}

/* ---- tasks that call the module --------------------------------------- */

struct CreateInstArg {
	EmeInstance *inst;
};

void task_create_instance(void *p)
{
	CreateInstArg *a = (CreateInstArg *)p;
	EmeInstance *inst = a->inst;
	void *obj = NULL;
	int v;

	for (v = 11; v >= 10 && obj == NULL; v--) {
		cdm_log("cdm: asking Widevine for interface %d", v);
		obj = inst->svc->module.create(v, "com.widevine.alpha", 18,
					       get_host, inst);
		if (obj != NULL) {
			inst->cdm_version = v;
		}
	}
	free(a);
	if (obj == NULL) {
		eme_lock(&inst->svc->lock);
		inst->init_done = true;
		inst->init_ok = false;
		eme_wake(&inst->svc->lock);
		eme_unlock(&inst->svc->lock);
		return;
	}
	inst->cdm = (cdm::ContentDecryptionModule_11 *)obj;
	cdm_log("cdm: Widevine interface %d made", inst->cdm_version);
	inst->cdm->Initialize(false, true, false);
}

struct GenArg {
	EmeInstance *inst;
	uint32_t promise_id;
	cdm::InitDataType type;
	uint8_t *data;
	uint32_t len;
};

void task_generate(void *p)
{
	GenArg *a = (GenArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->CreateSessionAndGenerateRequest(
			a->promise_id, cdm::kTemporary, a->type,
			a->data, a->len);
	}
	free(a->data);
	free(a);
}

struct UpdateArg {
	EmeInstance *inst;
	uint32_t promise_id;
	char *sid;
	uint32_t sid_len;
	uint8_t *data;
	uint32_t len;
};

void task_update(void *p)
{
	UpdateArg *a = (UpdateArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->UpdateSession(a->promise_id, a->sid,
					    a->sid_len, a->data, a->len);
	}
	free(a->sid);
	free(a->data);
	free(a);
}

struct CloseArg {
	EmeInstance *inst;
	uint32_t promise_id;
	char *sid;
	uint32_t sid_len;
};

void task_close(void *p)
{
	CloseArg *a = (CloseArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->CloseSession(a->promise_id, a->sid, a->sid_len);
	}
	free(a->sid);
	free(a);
}

struct DecArg {
	EmeInstance *inst;
	uint8_t *data;
	uint32_t size;
	struct media_crypt crypt;
	const uint8_t *iv;
	uint32_t iv_size;
	const uint8_t *subs;
	uint32_t n_subs;
	int64_t timestamp;
	bool done;
	bool ok;
	uint8_t *out;
	uint32_t out_len;
};

uint32_t scheme_of(uint32_t scheme)
{
	if (scheme == ((uint32_t)'c' << 24 | (uint32_t)'e' << 16 |
		       (uint32_t)'n' << 8 | (uint32_t)'c')) {
		return (uint32_t)cdm::EncryptionScheme::kCenc;
	}
	if (scheme == ((uint32_t)'c' << 24 | (uint32_t)'b' << 16 |
		       (uint32_t)'c' << 8 | (uint32_t)'s')) {
		return (uint32_t)cdm::EncryptionScheme::kCbcs;
	}
	return 0xffffffffu;
}

uint32_t decrypt_errors;
bool decrypt_ok_logged;

void decrypt_bad(const DecArg *d, const char *why, uint32_t st)
{
	if (decrypt_errors >= 8)
		return;
	decrypt_errors++;
	cdm_log("cdm: Widevine decrypt %s: status %u, %u bytes, timestamp "
		"%lld us, kid %02x%02x%02x%02x%02x%02x%02x%02x", why,
		(unsigned)st, (unsigned)d->size, (long long)d->timestamp,
		d->crypt.kid[0], d->crypt.kid[1], d->crypt.kid[2],
		d->crypt.kid[3], d->crypt.kid[4], d->crypt.kid[5],
		d->crypt.kid[6], d->crypt.kid[7]);
}

void subsample_of(const uint8_t *subs, uint32_t i, uint32_t *clear,
		  uint32_t *cipher)
{
	const uint8_t *q = subs + (size_t)i * 6;

	*clear = ((uint32_t)q[0] << 8) | q[1];
	*cipher = ((uint32_t)q[2] << 24) | ((uint32_t)q[3] << 16) |
		  ((uint32_t)q[4] << 8) | q[5];
}

/*
 * Common Encryption's cenc decrypts the encrypted runs of a sample as one
 * counter stream; the clear runs are not part of what the CDM decrypts.
 * The host joins the encrypted bytes, gives them to the CDM as one run,
 * and puts the decrypted bytes back between the clear runs, as Chromium
 * and Kodi's Widevine host do.
 */
bool cenc_decrypt(EmeInstance *inst, DecArg *d, const uint8_t *iv,
		  uint32_t iv_size)
{
	uint32_t n = d->n_subs, i, rpos = 0, csize = 0, sum = 0;
	uint8_t *cipher = NULL, *plain = NULL;
	bool ok = false;
	cdm::SubsampleEntry one;
	cdm::InputBuffer_2 in;
	cdm::Status st;
	void *mem;
	Block *out;

	if (n > 4096 || (n > 0 && d->subs == NULL)) {
		decrypt_bad(d, "had bad subsamples", 0);
		return false;
	}
	if (n == 0) {
		csize = d->size;
	} else {
		for (i = 0; i < n; i++) {
			uint32_t cl, ci;

			subsample_of(d->subs, i, &cl, &ci);
			if (cl > d->size - sum ||
			    ci > d->size - sum - cl) {
				decrypt_bad(d, "had bad subsamples", 0);
				return false;
			}
			sum += cl + ci;
			csize += ci;
		}
	}
	if (csize == 0) {
		plain = (uint8_t *)malloc(d->size ? d->size : 1);
		if (plain == NULL)
			return false;
		if (d->size != 0)
			memcpy(plain, d->data, d->size);
		d->out = plain;
		d->out_len = d->size;
		return true;
	}
	if (n == 0) {
		/* the whole sample is ciphertext: no copy to join */
	} else if (n == 1 && sum == csize && csize == d->size) {
		/* one cipher run filling the sample: no copy to join */
	} else {
		cipher = (uint8_t *)malloc(csize);
		if (cipher == NULL)
			return false;
		if (n == 0) {
			memcpy(cipher, d->data, csize);
		} else {
			uint32_t w = 0;

			rpos = 0;
			for (i = 0; i < n; i++) {
				uint32_t cl, ci;

				subsample_of(d->subs, i, &cl, &ci);
				rpos += cl;
				if (ci != 0)
					memcpy(cipher + w, d->data + rpos,
					       ci);
				w += ci;
				rpos += ci;
			}
		}
	}
	memset(&in, 0, sizeof(in));
	one.clear_bytes = 0;
	one.cipher_bytes = csize;
	in.data = cipher != NULL ? cipher : d->data;
	in.data_size = csize;
	in.encryption_scheme = cdm::EncryptionScheme::kCenc;
	in.key_id = d->crypt.kid;
	in.key_id_size = 16;
	in.iv = iv;
	in.iv_size = iv_size;
	in.subsamples = &one;
	in.num_subsamples = 1;
	in.timestamp = d->timestamp;
	mem = malloc(sizeof(Block));
	out = mem ? new (mem) Block() : NULL;
	if (out == NULL) {
		free(cipher);
		return false;
	}
	st = inst->cdm->Decrypt(in, out);
	if (st == cdm::kSuccess && out->DecryptedBuffer() != NULL) {
		cdm::Buffer *b = out->DecryptedBuffer();

		if (b->Size() == csize) {
			plain = (uint8_t *)malloc(d->size ? d->size : 1);
			if (plain != NULL) {
				if (n == 0) {
					memcpy(plain, b->Data(), d->size);
				} else {
					uint32_t w = 0, p = 0;

					rpos = 0;
					for (i = 0; i < n; i++) {
						uint32_t cl, ci;

						subsample_of(d->subs, i, &cl,
							     &ci);
						if (cl != 0)
							memcpy(plain + w,
							       d->data + rpos,
							       cl);
						w += cl;
						rpos += cl;
						if (ci != 0)
							memcpy(plain + w,
							       b->Data() + p,
							       ci);
						w += ci;
						rpos += ci;
						p += ci;
					}
					if (rpos < d->size)
						memcpy(plain + w,
						       d->data + rpos,
						       d->size - rpos);
				}
				d->out = plain;
				d->out_len = d->size;
				ok = true;
			}
		} else {
			decrypt_bad(d, "gave another size", (uint32_t)st);
		}
	} else if (st != cdm::kSuccess) {
		decrypt_bad(d, st == cdm::kNoKey ? "had no key" : "failed",
			    (uint32_t)st);
	} else {
		decrypt_bad(d, "gave no buffer", (uint32_t)st);
	}
	out->~Block();
	free(out);
	free(cipher);
	return ok;
}

void task_decrypt(void *p)
{
	DecArg *d = (DecArg *)p;
	uint32_t es = scheme_of(d->crypt.scheme);
	uint32_t nsubs = d->n_subs;
	uint32_t iv_size = d->iv_size;
	const uint8_t *iv = d->iv;
	cdm::SubsampleEntry *subs = NULL;
	cdm::SubsampleEntry one;
	cdm::InputBuffer_2 in;
	cdm::Status st;

	d->ok = false;
	if (d->inst->cdm == NULL || es == 0xffffffffu) {
		decrypt_bad(d, "could not be called", 0);
		goto done;
	}
	if (iv_size == 0) {
		iv = d->crypt.const_iv;
		iv_size = d->crypt.const_iv_size;
	}
	if (iv_size == 0 || iv_size > 16 ||
	    (d->n_subs > 0 && d->subs == NULL)) {
		decrypt_bad(d, "had no IV or subsamples", 0);
		goto done;
	}
	if (es == (uint32_t)cdm::EncryptionScheme::kCenc) {
		if (cenc_decrypt(d->inst, d, iv, iv_size)) {
			d->ok = true;
			if (!decrypt_ok_logged) {
				decrypt_ok_logged = true;
				cdm_log("cdm: Widevine decrypted a %u byte "
					"sample", (unsigned)d->size);
			}
		}
		goto done;
	}
	/* cbcs keeps its pattern and clear runs as the CDM's own subsamples */
	if (nsubs > 0) {
		uint32_t i;

		if (nsubs > 4096) {
			decrypt_bad(d, "had too many subsamples", 0);
			goto done;
		}
		subs = (cdm::SubsampleEntry *)malloc(sizeof(*subs) * nsubs);
		if (subs == NULL)
			goto done;
		for (i = 0; i < nsubs; i++)
			subsample_of(d->subs, i, &subs[i].clear_bytes,
				     &subs[i].cipher_bytes);
	} else {
		one.clear_bytes = 0;
		one.cipher_bytes = d->size;
		nsubs = 1;
	}
	memset(&in, 0, sizeof(in));
	in.data = d->data;
	in.data_size = d->size;
	in.encryption_scheme = (cdm::EncryptionScheme)es;
	in.key_id = d->crypt.kid;
	in.key_id_size = 16;
	in.iv = iv;
	in.iv_size = iv_size;
	in.subsamples = subs != NULL ? subs : &one;
	in.num_subsamples = nsubs;
	in.pattern.crypt_byte_block = d->crypt.crypt ? d->crypt.crypt : 1;
	in.pattern.skip_byte_block = d->crypt.skip;
	in.timestamp = d->timestamp;
	{
		void *mem = malloc(sizeof(Block));
		Block *out = mem ? new (mem) Block() : NULL;

		if (out == NULL) {
			free(subs);
			goto done;
		}
		st = d->inst->cdm->Decrypt(in, out);
		if (st == cdm::kSuccess && out->DecryptedBuffer() != NULL) {
			cdm::Buffer *b = out->DecryptedBuffer();

			if (b->Size() == d->size) {
				d->out = (uint8_t *)malloc(d->size ? d->size : 1);
				if (d->out != NULL) {
					memcpy(d->out, b->Data(), d->size);
					d->out_len = d->size;
					d->ok = true;
					if (!decrypt_ok_logged) {
						decrypt_ok_logged = true;
						cdm_log("cdm: Widevine decrypted "
							"a %u byte sample",
							(unsigned)d->size);
					}
				}
			} else {
				decrypt_bad(d, "gave another size",
					    (uint32_t)st);
			}
		} else if (st != cdm::kSuccess) {
			decrypt_bad(d, st == cdm::kNoKey ? "had no key" :
				    "failed", (uint32_t)st);
		} else {
			decrypt_bad(d, "gave no buffer", (uint32_t)st);
		}
		out->~Block();
		free(out);
	}
	free(subs);
done:
	eme_lock(&d->inst->svc->lock);
	d->done = true;
	eme_wake(&d->inst->svc->lock);
	eme_unlock(&d->inst->svc->lock);
}

void set_error(struct vita_cdm_result *r, const char *msg)
{
	memset(r, 0, sizeof(*r));
	snprintf(r->error, sizeof(r->error), "%s", msg ? msg : "error");
}

/* ---- copy helpers ----------------------------------------------------- */

uint8_t *copy_bytes(const uint8_t *p, uint32_t n)
{
	uint8_t *q = (uint8_t *)malloc(n ? n : 1);

	if (q != NULL && n != 0)
		memcpy(q, p, n);
	return q;
}

void take_messages_locked(EmeSession *sess, struct vita_cdm_result *out)
{
	EmeMessage *m = sess->msg_head;
	uint32_t count = sess->n_msgs, i = 0;

	sess->msg_head = sess->msg_tail = NULL;
	sess->n_msgs = 0;
	if (m == NULL)
		return;
	out->messages = (struct vita_cdm_message *)calloc(count,
							  sizeof(*out->messages));
	if (out->messages != NULL) {
		while (m != NULL && i < count) {
			out->messages[i].data = copy_bytes(m->data, m->len);
			out->messages[i].len = m->len;
			out->messages[i].type = m->type;
			if (out->messages[i].data == NULL)
				break;
			i++;
			m = m->next;
		}
		out->n_messages = i;
	}
	free_messages(sess->msg_head);
	/* m may have been advanced; the list is detached, free it */
	while (m != NULL) {
		EmeMessage *n = m->next;

		free(m->data);
		free(m);
		m = n;
	}
}

void take_keys_locked(EmeSession *sess, struct vita_cdm_result *out)
{
	uint32_t i;

	if (sess == NULL || sess->n_keys == 0)
		return;
	out->keys = (struct vita_cdm_key *)calloc(sess->n_keys,
						  sizeof(*out->keys));
	if (out->keys == NULL)
		return;
	for (i = 0; i < sess->n_keys; i++) {
		out->keys[i].kid = copy_bytes(sess->keys[i].kid,
					      sess->keys[i].kid_len);
		out->keys[i].kid_len = sess->keys[i].kid_len;
		out->keys[i].status = sess->keys[i].status;
		if (out->keys[i].kid == NULL)
			break;
		out->n_keys++;
	}
}

} /* namespace */

/* ---- C API ------------------------------------------------------------ */

extern "C" {

bool vita_cdm_widevine_available(void)
{
	struct stat st;

	return stat(WIDEVINE_MODULE_PATH, &st) == 0 && st.st_size > 0;
}

int vita_cdm_media_keys_new(void)
{
	EmeService *s = get_service();
	EmeInstance *inst;
	CreateInstArg *arg;
	int handle;

	if (s == NULL)
		return 0;
	inst = (EmeInstance *)calloc(1, sizeof(*inst));
	if (inst == NULL)
		return 0;
	inst->svc = s;
	inst->next_promise = 1000;
	eme_lock(&s->lock);
	handle = ++s->next_handle;
	inst->handle = handle;
	inst->next = s->instances;
	s->instances = inst;
	eme_unlock(&s->lock);
	arg = (CreateInstArg *)malloc(sizeof(*arg));
	if (arg == NULL) {
		return 0;
	}
	arg->inst = inst;
	post_task(s, task_create_instance, arg, 0);
	eme_lock(&s->lock);
	{
		int64_t until = now_ms() + 60000;

		while (!inst->init_done && now_ms() < until) {
			wait_until(&s->lock, until);
		}
	}
	if (!inst->init_done || !inst->init_ok) {
		eme_unlock(&s->lock);
		cdm_log("cdm: Widevine instance could not be made");
		return 0;
	}
	eme_unlock(&s->lock);
	return handle;
}

void vita_cdm_media_keys_free(int mk)
{
	EmeService *s = eme_service;

	(void)mk;
	(void)s;
	/* The service outlives the page; keeping the instance until the
	 * process exits is harmless, and avoids a module callback racing
	 * Destroy(). */
}

void vita_cdm_result_free(struct vita_cdm_result *r)
{
	uint32_t i;

	if (r == NULL)
		return;
	free(r->session_id);
	for (i = 0; i < r->n_messages; i++)
		free(r->messages[i].data);
	free(r->messages);
	for (i = 0; i < r->n_keys; i++)
		free(r->keys[i].kid);
	free(r->keys);
	memset(r, 0, sizeof(*r));
}

bool vita_cdm_generate(int mk, const char *init_type,
		       const uint8_t *init, uint32_t init_len,
		       struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeWait wait;
	GenArg *arg;
	cdm::InitDataType type;
	uint32_t promise_id;
	int64_t until;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL) {
		set_error(out, "no Widevine instance");
		return false;
	}
	if (init_type != NULL && strcmp(init_type, "keyids") == 0)
		type = cdm::kKeyIds;
	else if (init_type != NULL && strcmp(init_type, "cenc") == 0)
		type = cdm::kCenc;
	else {
		set_error(out, "unsupported init data type");
		return false;
	}
	if (init == NULL || init_len == 0 || init_len > (4u << 20)) {
		set_error(out, "bad init data");
		return false;
	}
	arg = (GenArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return false;
	arg->data = copy_bytes(init, init_len);
	if (arg->data == NULL) {
		free(arg);
		return false;
	}
	memset(&wait, 0, sizeof(wait));
	wait.inst = inst;
	wait.kind = EME_WAIT_GENERATE;
	eme_lock(&s->lock);
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	arg->type = type;
	arg->len = init_len;
	post_task(s, task_generate, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 120000;
	for (;;) {
		EmeSession *sess = NULL;

		if (wait.got_session) {
			sess = find_session_locked(inst, wait.sid,
						   wait.sid_len, false);
		}
		if (wait.rejected ||
		    (wait.got_session && sess != NULL && sess->n_msgs > 0)) {
			break;
		}
		if (now_ms() >= until) {
			break;
		}
		wait_until(&s->lock, until);
	}
	/* unlink the wait before it leaves the stack */
	{
		EmeWait **pp = &inst->waits;

		while (*pp != NULL) {
			if (*pp == &wait) {
				*pp = wait.next;
				break;
			}
			pp = &(*pp)->next;
		}
	}
	if (wait.rejected) {
		out->ok = false;
		out->exception = wait.exception;
		out->system_code = wait.system_code;
		snprintf(out->error, sizeof(out->error), "%s",
			 wait.error[0] ? wait.error : "rejected");
		eme_unlock(&s->lock);
		return false;
	}
	if (!wait.got_session) {
		eme_unlock(&s->lock);
		set_error(out, "the module gave no session");
		return false;
	}
	{
		EmeSession *sess = find_session_locked(inst, wait.sid,
						       wait.sid_len, false);

		if (sess == NULL || sess->n_msgs == 0) {
			eme_unlock(&s->lock);
			set_error(out, "the module gave no licence request");
			return false;
		}
		out->ok = true;
		out->session_id = (char *)malloc(sess->id_len + 1);
		if (out->session_id == NULL) {
			eme_unlock(&s->lock);
			set_error(out, "out of memory");
			return false;
		}
		memcpy(out->session_id, sess->id, sess->id_len);
		out->session_id[sess->id_len] = '\0';
		out->session_id_len = sess->id_len;
		take_messages_locked(sess, out);
	}
	eme_unlock(&s->lock);
	return true;
}

bool vita_cdm_update(int mk, const char *sid, uint32_t sid_len,
		     const uint8_t *response, uint32_t response_len,
		     struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeSession *sess;
	EmeWait wait;
	UpdateArg *arg;
	uint32_t promise_id, gen0;
	int64_t until;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL) {
		set_error(out, "no Widevine instance");
		return false;
	}
	if (sid == NULL || sid_len == 0 || response == NULL ||
	    response_len == 0 || response_len > (8u << 20)) {
		set_error(out, "bad update");
		return false;
	}
	arg = (UpdateArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return false;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	arg->data = copy_bytes(response, response_len);
	if (arg->sid == NULL || arg->data == NULL) {
		free(arg->sid);
		free(arg->data);
		free(arg);
		return false;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	arg->len = response_len;
	memset(&wait, 0, sizeof(wait));
	wait.inst = inst;
	wait.kind = EME_WAIT_UPDATE;
	eme_lock(&s->lock);
	sess = find_session_locked(inst, sid, sid_len, false);
	gen0 = sess != NULL ? sess->keys_gen : 0;
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	post_task(s, task_update, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 120000;
	while (!wait.resolved && !wait.rejected && now_ms() < until) {
		wait_until(&s->lock, until);
	}
	/* Widevine resolves the promise before it calls OnSessionKeysChange;
	 * wait for that call (or a moment when there is none) so the page
	 * sees the usable keys the licence gave, as Chrome's update does */
	if (wait.resolved && !wait.rejected) {
		int64_t grace = now_ms() + 500;

		while (!wait.rejected && now_ms() < grace) {
			EmeSession *now = find_session_locked(inst, sid,
							     sid_len, false);

			if (now == NULL || now->keys_gen != gen0)
				break;
			wait_until(&s->lock, grace);
		}
	}
	{
		EmeWait **pp = &inst->waits;

		while (*pp != NULL) {
			if (*pp == &wait) {
				*pp = wait.next;
				break;
			}
			pp = &(*pp)->next;
		}
	}
	if (wait.rejected) {
		out->ok = false;
		out->exception = wait.exception;
		out->system_code = wait.system_code;
		snprintf(out->error, sizeof(out->error), "%s",
			 wait.error[0] ? wait.error : "rejected");
		eme_unlock(&s->lock);
		return false;
	}
	if (!wait.resolved) {
		eme_unlock(&s->lock);
		set_error(out, "the module did not answer the update");
		return false;
	}
	sess = find_session_locked(inst, sid, sid_len, false);
	out->ok = true;
	out->session_id = (char *)malloc(sid_len + 1);
	if (out->session_id != NULL) {
		memcpy(out->session_id, sid, sid_len);
		out->session_id[sid_len] = '\0';
		out->session_id_len = sid_len;
	}
	take_keys_locked(sess, out);
	eme_unlock(&s->lock);
	return true;
}

bool vita_cdm_close(int mk, const char *sid, uint32_t sid_len,
		    struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeWait wait;
	CloseArg *arg;
	uint32_t promise_id;
	int64_t until;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL) {
		set_error(out, "no Widevine instance");
		return false;
	}
	if (sid == NULL || sid_len == 0) {
		set_error(out, "bad session");
		return false;
	}
	arg = (CloseArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return false;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	if (arg->sid == NULL) {
		free(arg);
		return false;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	memset(&wait, 0, sizeof(wait));
	wait.inst = inst;
	wait.kind = EME_WAIT_CLOSE;
	eme_lock(&s->lock);
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	post_task(s, task_close, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 30000;
	while (!wait.resolved && !wait.rejected && now_ms() < until) {
		wait_until(&s->lock, until);
	}
	{
		EmeWait **pp = &inst->waits;

		while (*pp != NULL) {
			if (*pp == &wait) {
				*pp = wait.next;
				break;
			}
			pp = &(*pp)->next;
		}
	}
	if (wait.rejected) {
		out->ok = false;
		out->exception = wait.exception;
		out->system_code = wait.system_code;
		snprintf(out->error, sizeof(out->error), "%s",
			 wait.error[0] ? wait.error : "rejected");
		eme_unlock(&s->lock);
		return false;
	}
	eme_unlock(&s->lock);
	out->ok = true;
	return true;
}

bool vita_cdm_decrypt(int mk, const struct media_crypt *crypt,
		      uint8_t *data, uint32_t size,
		      const uint8_t *iv, uint32_t iv_size,
		      const uint8_t *subs, uint32_t n_subs,
		      int64_t timestamp, uint8_t **out, uint32_t *out_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	DecArg arg;

	*out = NULL;
	*out_len = 0;
	if (s == NULL || crypt == NULL || data == NULL ||
	    (inst = find_instance(s, mk)) == NULL) {
		return false;
	}
	memset(&arg, 0, sizeof(arg));
	arg.inst = inst;
	arg.data = data;
	arg.size = size;
	arg.crypt = *crypt;
	arg.iv = iv;
	arg.iv_size = iv_size;
	arg.subs = subs;
	arg.n_subs = n_subs;
	arg.timestamp = timestamp;
	post_task(s, task_decrypt, &arg, 0);
	eme_lock(&s->lock);
	while (!arg.done)
		wait_until(&s->lock, now_ms() + 1000);
	eme_unlock(&s->lock);
	if (arg.ok) {
		*out = arg.out;
		*out_len = arg.out_len;
		return true;
	}
	return false;
}

void vita_cdm_free(void *p)
{
	free(p);
}

} /* extern "C" */
