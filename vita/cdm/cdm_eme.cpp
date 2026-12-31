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

/* the test harness gives ux0: a directory of its own (tests/harness/stubs.c) */
#ifdef VITASURF_CDM_HARNESS
extern "C" const char *harness_cdm_path(const char *name);
#define CDM_PATH(name) harness_cdm_path(name)
#else
#define CDM_PATH(name) "ux0:data/VitaSurf/cdm" name
#endif

#define WIDEVINE_DIR	     CDM_PATH("")
#define WIDEVINE_MODULE_PATH CDM_PATH("/libwidevinecdm.so")
#define WIDEVINE_STORE_PATH  CDM_PATH("/store")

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
#if defined(__arm__)
	char err[160];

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

class HostVideoFrame : public cdm::VideoFrame {
public:
	HostVideoFrame() : fmt_(cdm::kUnknownVideoFormat), buf_(NULL),
		width_(0), height_(0), ts_(0) {
		uint32_t i;

		for (i = 0; i < cdm::kMaxPlanes; i++) {
			off_[i] = 0;
			stride_[i] = 0;
		}
	}
	~HostVideoFrame() override {
		if (buf_ != NULL)
			buf_->Destroy();
	}
	void SetFormat(cdm::VideoFormat f) override { fmt_ = f; }
	cdm::VideoFormat Format() const override { return fmt_; }
	void SetSize(cdm::Size s) override {
		width_ = s.width;
		height_ = s.height;
	}
	cdm::Size Size() const override {
		cdm::Size s;

		s.width = width_;
		s.height = height_;
		return s;
	}
	void SetFrameBuffer(cdm::Buffer *b) override {
		if (buf_ != NULL)
			buf_->Destroy();
		buf_ = b;
	}
	cdm::Buffer *FrameBuffer() override { return buf_; }
	void SetPlaneOffset(cdm::VideoPlane p, uint32_t o) override {
		if (p < cdm::kMaxPlanes)
			off_[p] = o;
	}
	uint32_t PlaneOffset(cdm::VideoPlane p) override {
		return p < cdm::kMaxPlanes ? off_[p] : 0;
	}
	void SetStride(cdm::VideoPlane p, uint32_t s) override {
		if (p < cdm::kMaxPlanes)
			stride_[p] = s;
	}
	uint32_t Stride(cdm::VideoPlane p) override {
		return p < cdm::kMaxPlanes ? stride_[p] : 0;
	}
	void SetTimestamp(int64_t t) override { ts_ = t; }
	int64_t Timestamp() const override { return ts_; }
private:
	cdm::VideoFormat fmt_;
	cdm::Buffer *buf_;
	int width_, height_;
	uint32_t off_[cdm::kMaxPlanes];
	uint32_t stride_[cdm::kMaxPlanes];
	int64_t ts_;
};

/* ---- state ------------------------------------------------------------ */

struct EmeService;
struct EmeInstance;
struct EmeSession;
struct EmeWait;
struct EmeOp;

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
	uint32_t reported_keys_gen;
	uint32_t expiry_gen;
	uint32_t reported_expiry_gen;
	bool has_expiration;
	double expiration;	/* cdm::Time, seconds; 0 for none */
	bool closed;		/* gone once poll has said so */
	EmeSession *next;
};

enum {
	EME_WAIT_GENERATE = 1,
	EME_WAIT_UPDATE,
	EME_WAIT_CLOSE,
	EME_WAIT_LOAD,
	EME_WAIT_REMOVE,
	EME_WAIT_CERT
};

struct EmeWait {
	EmeWait *next;
	EmeInstance *inst;
	uint32_t promise_id;
	int kind;
	bool got_session, not_found, resolved, rejected;
	char sid[256];
	uint32_t sid_len;
	uint32_t exception, system_code;
	char error[160];
};

enum {
	EME_OP_CERT = 1,
	EME_OP_LOAD,
	EME_OP_REMOVE,
	EME_OP_GENERATE,
	EME_OP_UPDATE,
	EME_OP_CLOSE,
	EME_OP_CREATE,
	EME_OP_POLICY
};

struct EmeOp {
	EmeOp *next;
	uint32_t id;
	uint32_t promise_id;
	int kind;
	bool done;
	bool got_session;
	bool promise_resolved;
	EmeSession *sess;
	uint32_t keys_base;
	char sid[256];
	uint32_t sid_len;
	struct vita_cdm_result res;
};

struct EmeInstance {
	EmeService *svc;
	int handle;
	cdm::ContentDecryptionModule_11 *cdm;
	void *host10, *host11;
	int cdm_version;
	bool persistent_state;	/* the page lets it keep state */
	uint32_t create_promise;	/* the operation that makes it */
	bool video_ready;
	int video_w, video_h;
	EmeSession *sessions;
	EmeWait *waits;
	EmeOp *ops;
	uint32_t next_promise;
	uint32_t next_op;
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
	EmeInstance *gone;	/* what is left of those let go */
	int next_handle;
	bool failed;
};

EmeService *eme_service;

/* ---- task loop -------------------------------------------------------- */

/* false, and arg still the caller's, when it will not be run */
bool post_task(EmeService *s, void (*fn)(void *), void *arg, int64_t due)
{
	EmeTask *t = (EmeTask *)malloc(sizeof(*t));
	EmeTask **at;

	if (t == NULL) {
		return false;
	}
	t->fn = fn;
	t->arg = arg;
	t->due = due;
	eme_lock(&s->lock);
	if (s->failed) {
		/* the module could not be loaded: nothing runs tasks */
		eme_unlock(&s->lock);
		free(t);
		return false;
	}
	for (at = &s->tasks; *at != NULL && (*at)->due <= due;
	     at = &(*at)->next)
		;
	t->next = *at;
	*at = t;
	eme_wake(&s->lock);
	eme_unlock(&s->lock);
	return true;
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

void free_session(EmeSession *s)
{
	free_keys(s->keys, s->n_keys);
	free_messages(s->msg_head);
	free(s->id);
	free(s);
}

void reject_op_locked(EmeOp *op, uint32_t exception, uint32_t code,
		      const char *msg, uint32_t n);

/* a session that has closed, once the page has been told */
void drop_session_locked(EmeInstance *inst, EmeSession *s)
{
	EmeSession **at;
	EmeOp *op;

	for (op = inst->ops; op != NULL; op = op->next) {
		if (op->sess != s)
			continue;
		op->sess = NULL;
		/* closed before it had a licence request to give */
		if (op->kind == EME_OP_GENERATE)
			reject_op_locked(op, 2, 0, "the session closed", 18);
	}
	for (at = &inst->sessions; *at != NULL; at = &(*at)->next) {
		if (*at == s) {
			*at = s->next;
			free_session(s);
			return;
		}
	}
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

EmeOp *find_op_locked(EmeInstance *inst, uint32_t promise_id)
{
	EmeOp *op;

	for (op = inst->ops; op != NULL; op = op->next) {
		if (op->promise_id == promise_id)
			return op;
	}
	return NULL;
}

void reject_op_locked(EmeOp *op, uint32_t exception, uint32_t code,
		      const char *msg, uint32_t n)
{
	uint32_t k;

	if (op == NULL || op->done)
		return;
	op->res.ok = false;
	op->res.exception = exception;
	op->res.system_code = code;
	k = n < sizeof(op->res.error) - 1 ? n :
		(uint32_t)sizeof(op->res.error) - 1;
	if (msg != NULL && k != 0)
		memcpy(op->res.error, msg, k);
	op->res.error[k] = '\0';
	op->done = true;
}

/* ---- Production Host_10 / Host_11 ------------------------------------- */

void post_simple(EmeInstance *inst, int what);
void host_set_timer(EmeInstance *inst, int64_t delay_ms, void *context);
void put_session_id(EmeSession *sess, struct vita_cdm_result *out);
void take_keys_locked(EmeSession *sess, struct vita_cdm_result *out);
void take_expiration_locked(EmeSession *sess, struct vita_cdm_result *out);
void finalize_generate_op_locked(EmeOp *op);
void finalize_update_op_locked(EmeOp *op);
struct OpTimerArg {
	EmeInstance *inst;
	uint32_t promise_id;
};
void op_update_timeout(void *p);

/* the operation that made the instance, answered once */
void finish_create_locked(EmeInstance *inst, bool ok, const char *why)
{
	EmeOp *op = find_op_locked(inst, inst->create_promise);

	if (op == NULL || op->done)
		return;
	if (ok) {
		op->res.ok = true;
		op->done = true;
	} else {
		reject_op_locked(op, 1, 0, why, (uint32_t)strlen(why));
	}
}

class EmeHost10;
class EmeHost11;

class EmeFile : public cdm::FileIO {
public:
	EmeFile(EmeService *svc, cdm::FileIOClient *client) :
		svc_(svc), client_(client), path_{0}, open_(false), data_(NULL),
		size_(0), status_(cdm::FileIOClient::Status::kError),
		answers_(0), closed_(false) {}
	void Open(const char *name, uint32_t size) override;
	void Read() override;
	void Write(const uint8_t *data, uint32_t size) override;
	/* it goes once no answer to the module is on its way through the
	 * tasks: the module may close it before one comes, and its client is
	 * not there to be told then */
	void Close() override
	{
		closed_ = true;
		if (answers_ == 0) {
			this->~EmeFile();
			free(this);
		}
	}
	/* an answer has come up: whether the client is still to be told */
	bool answering()
	{
		answers_--;
		if (!closed_)
			return true;
		Close();
		return false;
	}
	void answer(void (*fn)(void *), void *arg)
	{
		answers_++;
		if (!post_task(svc_, fn, arg, 0)) {
			answers_--;
			free(arg);
		}
	}
	EmeService *svc_;
	cdm::FileIOClient *client_;
	char path_[300];
	bool open_;
	uint8_t *data_;
	uint32_t size_;
	cdm::FileIOClient::Status status_;
	unsigned int answers_;
	bool closed_;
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
	if (a->file->answering())
		a->file->client_->OnOpenComplete(a->status);
	free(a);
}
void file_read_done(void *p)
{
	FileReadArg *a = (FileReadArg *)p;
	if (a->file->answering())
		a->file->client_->OnReadComplete(a->status, a->data,
						 a->size);
	free(a->data);
	free(a);
}
void file_write_done(void *p)
{
	FileWriteArg *a = (FileWriteArg *)p;
	if (a->file->answering())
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
		answer(file_open_done, a);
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
		answer(file_read_done, a);
	} else {
		free(data_);
		data_ = NULL;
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
		answer(file_write_done, a);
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
		finish_create_locked(inst_, success,                         \
			"Widevine refused to initialise");                   \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine instance %s",                         \
			success ? "is initialised" : "refused to initialise"); \
	}                                                                    \
	void OnResolveKeyStatusPromise(uint32_t id,                          \
				       cdm::KeyStatus status) override {     \
		eme_lock(&inst_->svc->lock);                                 \
		EmeOp *op = find_op_locked(inst_, id);                       \
		if (op != NULL && op->kind == EME_OP_POLICY && !op->done) {  \
			op->res.ok = true;                                   \
			op->res.status = (uint32_t)status;                   \
			op->done = true;                                     \
		}                                                            \
		eme_unlock(&inst_->svc->lock);                               \
	}                                                                    \
	void OnResolveNewSessionPromise(uint32_t id, const char *sid,        \
					uint32_t n) override {               \
		eme_lock(&inst_->svc->lock);                       \
		EmeWait *w = find_wait_locked(inst_, id);                    \
		if (w != NULL && (w->kind == EME_WAIT_GENERATE ||            \
				  w->kind == EME_WAIT_LOAD)) {               \
			if (sid != NULL && n > 0) {                          \
				uint32_t k = n < sizeof(w->sid) - 1 ? n :    \
					(uint32_t)sizeof(w->sid) - 1;        \
				memcpy(w->sid, sid, k);                      \
				w->sid[k] = '\0';                            \
				w->sid_len = k;                              \
				w->got_session = true;                       \
				find_session_locked(inst_, sid, n, true);    \
				cdm_log("cdm: Widevine made a session (%u "  \
					"characters)", (unsigned)n);         \
			} else if (w->kind == EME_WAIT_LOAD) {               \
				w->not_found = true;                         \
				w->resolved = true;                          \
				cdm_log("cdm: Widevine has no such persisted " \
					"session");                          \
			}                                                    \
			if (w->kind == EME_WAIT_LOAD && w->got_session)      \
				w->resolved = true;                          \
		}                                                            \
		EmeOp *op = find_op_locked(inst_, id);                       \
		if (op != NULL && op->kind == EME_OP_LOAD && !op->done) {    \
			op->res.ok = true;                                   \
			if (sid != NULL && n > 0) {                          \
				EmeSession *sess =                           \
					find_session_locked(inst_, sid, n,   \
							    true);           \
				if (sess != NULL) {                          \
					put_session_id(sess, &op->res);      \
					take_keys_locked(sess, &op->res);    \
					sess->reported_keys_gen =            \
						sess->keys_gen;              \
					take_expiration_locked(sess,         \
							       &op->res);    \
				} else {                                     \
					op->res.ok = false;                  \
					op->res.exception = 3;               \
				}                                            \
			} else {                                             \
				op->res.not_found = true;                    \
			}                                                    \
			op->done = true;                                     \
		} else if (op != NULL && op->kind == EME_OP_GENERATE &&      \
			   !op->done) {                                      \
			if (sid != NULL && n > 0) {                          \
				uint32_t k = n < sizeof(op->sid) - 1 ? n :   \
					(uint32_t)sizeof(op->sid) - 1;       \
				EmeSession *sess;                            \
				memcpy(op->sid, sid, k);                     \
				op->sid[k] = '\0';                           \
				op->sid_len = k;                             \
				op->got_session = true;                      \
				sess = find_session_locked(inst_, sid, n,    \
							   true);        \
				op->sess = sess;                             \
				if (sess != NULL && sess->n_msgs > 0)        \
					finalize_generate_op_locked(op);     \
			} else {                                             \
				reject_op_locked(op, 2, 0,                   \
						 "the module gave no session", \
						 26);                        \
			}                                                    \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
	}                                                                    \
	void OnResolvePromise(uint32_t id) override {                       \
		struct OpTimerArg *grace = NULL;                             \
		eme_lock(&inst_->svc->lock);                       \
		EmeWait *w = find_wait_locked(inst_, id);                    \
		if (w != NULL)                                               \
			w->resolved = true;                                  \
		EmeOp *op = find_op_locked(inst_, id);                       \
		if (op != NULL && !op->done) {                               \
			if (op->kind == EME_OP_CERT ||                       \
			    op->kind == EME_OP_REMOVE ||                     \
			    op->kind == EME_OP_CLOSE) {                      \
				op->res.ok = true;                           \
				op->done = true;                             \
			} else if (op->kind == EME_OP_UPDATE) {              \
				op->promise_resolved = true;                 \
				if (op->sess == NULL ||                      \
				    op->sess->keys_gen != op->keys_base) {   \
					finalize_update_op_locked(op);       \
				} else {                                     \
					struct OpTimerArg *a =               \
						(struct OpTimerArg *)malloc( \
							sizeof(*a));         \
					if (a != NULL) {                     \
						a->inst = inst_;             \
						a->promise_id = id;          \
						grace = a;                   \
					} else {                             \
						finalize_update_op_locked(op); \
					}                                    \
				}                                            \
			}                                                    \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		if (grace != NULL &&                                         \
		    !post_task(inst_->svc, op_update_timeout, grace,         \
			       now_ms() + 500)) {                            \
			free(grace);                                         \
			eme_lock(&inst_->svc->lock);                         \
			finalize_update_op_locked(find_op_locked(inst_, id)); \
			eme_unlock(&inst_->svc->lock);                       \
		}                                                            \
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
		EmeOp *op = find_op_locked(inst_, id);                       \
		if (op != NULL)                                              \
			reject_op_locked(op, (uint32_t)e, code, msg, n);     \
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
		if (sess != NULL) {                                          \
			EmeOp *op;                                           \
			for (op = inst_->ops; op != NULL; op = op->next)     \
				if (op->kind == EME_OP_GENERATE &&           \
				    !op->done && op->got_session &&          \
				    op->sess == sess)                        \
					finalize_generate_op_locked(op);     \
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
		if (sess != NULL) {                                          \
			EmeOp *op;                                           \
			sess->keys_gen++;                                    \
			for (op = inst_->ops; op != NULL; op = op->next)     \
				if (op->kind == EME_OP_UPDATE &&             \
				    !op->done && op->promise_resolved &&     \
				    op->sess == sess)                        \
					finalize_update_op_locked(op);       \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine session has %u keys, %u usable",      \
			(unsigned)count, (unsigned)usable);                  \
		(void)more;                                                  \
	}                                                                    \
	void OnExpirationChange(const char *sid, uint32_t sn,                \
				cdm::Time t) override {                      \
		eme_lock(&inst_->svc->lock);                       \
		EmeSession *sess = find_session_locked(inst_, sid, sn, true); \
		if (sess != NULL) {                                          \
			sess->has_expiration = t > 0;                        \
			sess->expiration = t > 0 ? (double)t : 0.0;          \
			sess->expiry_gen++;                                  \
		}                                                            \
		eme_wake(&inst_->svc->lock);                   \
		eme_unlock(&inst_->svc->lock);                     \
		cdm_log("cdm: Widevine session expires at %.0f",             \
			(double)t);                                          \
	}                                                                    \
	void OnSessionClosed(const char *sid, uint32_t sn) override {        \
		eme_lock(&inst_->svc->lock);                       \
		EmeSession *sess = find_session_locked(inst_, sid, sn, false); \
		if (sess != NULL) {                                          \
			sess->closed = true;                                 \
		}                                                            \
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
	if (!post_task(inst->svc, simple_done, a, 0))
		free(a);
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
	if (!post_task(inst->svc, timer_done, a,
		       now_ms() + (delay_ms > 0 ? delay_ms : 0)))
		free(a);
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

/* no module: what was asked meanwhile is refused, and what is asked from
 * here on is refused as it is asked (post_task) */
void service_failed(EmeService *s)
{
	static const char why[] = "the Widevine module could not be loaded";
	EmeInstance *inst;
	EmeTask *t;
	EmeOp *op;

	eme_lock(&s->lock);
	s->failed = true;
	for (inst = s->instances; inst != NULL; inst = inst->next)
		for (op = inst->ops; op != NULL; op = op->next)
			reject_op_locked(op, 1, 0, why, sizeof(why) - 1);
	t = s->tasks;
	s->tasks = NULL;
	eme_unlock(&s->lock);
	/* each finds that there is no module, and frees what it was given */
	while (t != NULL) {
		EmeTask *next = t->next;

		t->fn(t->arg);
		free(t);
		t = next;
	}
}

void *service_main(void *arg)
{
	EmeService *s = (EmeService *)arg;

#if defined(__arm__)
	elf_thread_enter();
	sceKernelDelayThread(10000);
#endif
	mkdir(WIDEVINE_DIR, 0777);
	mkdir(WIDEVINE_STORE_PATH, 0777);
	if (!module_open(&s->module, WIDEVINE_MODULE_PATH)) {
		service_failed(s);
		return NULL;
	}
	if (s->module.init) {
		cdm_log("cdm: calling InitializeCdmModule_4");
		s->module.init();
	}
	if (s->module.version) {
		cdm_log("cdm: Widevine version %s", s->module.version());
	}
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

/* the service, its thread begun and the module being loaded on it: the
 * page's thread does not wait, as it writes the log the loader waits for
 * (cdm_log_settle) */
EmeService *get_service(void)
{
	EmeService *s;
	pthread_t th;
	pthread_attr_t attr;
	int r;

	if (eme_service != NULL)
		return eme_service->failed ? NULL : eme_service;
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
	return s;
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

	for (v = 11; v >= 10 && obj == NULL && inst->svc->module.create != NULL;
	     v--) {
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
		finish_create_locked(inst, false,
				     "Widevine made no instance");
		eme_unlock(&inst->svc->lock);
		return;
	}
	inst->cdm = (cdm::ContentDecryptionModule_11 *)obj;
	cdm_log("cdm: Widevine interface %d made", inst->cdm_version);
	inst->cdm->Initialize(false, inst->persistent_state, false);
}

void task_create_timeout(void *p)
{
	CreateInstArg *a = (CreateInstArg *)p;
	EmeInstance *inst = a->inst;

	free(a);
	eme_lock(&inst->svc->lock);
	finish_create_locked(inst, false, "Widevine did not initialise");
	eme_unlock(&inst->svc->lock);
}

/*
 * The instance has left the service's list, so nothing asks more of it.
 * Its own block, some 100 bytes, stays: a timer or an answer of the module's may be
 * waiting among the tasks still, and finds that cdm is NULL.
 */
void task_destroy_instance(void *p)
{
	EmeInstance *inst = (EmeInstance *)p;
	EmeSession *sess;
	EmeOp *op;

	if (inst->cdm != NULL) {
		inst->cdm->Destroy();
		inst->cdm = NULL;
		inst->video_ready = false;
	}
	eme_lock(&inst->svc->lock);
	while ((op = inst->ops) != NULL) {
		inst->ops = op->next;
		vita_cdm_result_free(&op->res);
		free(op);
	}
	while ((sess = inst->sessions) != NULL) {
		inst->sessions = sess->next;
		free_session(sess);
	}
	inst->next = inst->svc->gone;
	inst->svc->gone = inst;
	eme_unlock(&inst->svc->lock);
	cdm_log("cdm: a Widevine instance has gone");
}

struct GenArg {
	EmeInstance *inst;
	uint32_t promise_id;
	cdm::SessionType session_type;
	cdm::InitDataType type;
	uint8_t *data;
	uint32_t len;
};

void task_generate(void *p)
{
	GenArg *a = (GenArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->CreateSessionAndGenerateRequest(
			a->promise_id, a->session_type, a->type,
			a->data, a->len);
	}
	free(a->data);
	free(a);
}

struct LoadArg {
	EmeInstance *inst;
	uint32_t promise_id;
	char *sid;
	uint32_t sid_len;
};

void task_load(void *p)
{
	LoadArg *a = (LoadArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->LoadSession(a->promise_id,
					  cdm::kPersistentLicense,
					  a->sid, a->sid_len);
	}
	free(a->sid);
	free(a);
}

struct PolicyArg {
	EmeInstance *inst;
	uint32_t promise_id;
	uint32_t hdcp;
};

void task_policy(void *p)
{
	PolicyArg *a = (PolicyArg *)p;

	if (a->inst->cdm != NULL) {
		cdm::Policy policy;

		policy.min_hdcp_version = (cdm::HdcpVersion)a->hdcp;
		a->inst->cdm->GetStatusForPolicy(a->promise_id, policy);
	}
	free(a);
}

struct CertArg {
	EmeInstance *inst;
	uint32_t promise_id;
	uint8_t *data;
	uint32_t len;
};

void task_set_cert(void *p)
{
	CertArg *a = (CertArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->SetServerCertificate(a->promise_id, a->data,
						   a->len);
	}
	free(a->data);
	free(a);
}

struct RemoveArg {
	EmeInstance *inst;
	uint32_t promise_id;
	char *sid;
	uint32_t sid_len;
};

void task_remove(void *p)
{
	RemoveArg *a = (RemoveArg *)p;

	if (a->inst->cdm != NULL) {
		a->inst->cdm->RemoveSession(a->promise_id, a->sid,
					    a->sid_len);
	}
	free(a->sid);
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

/* ---- video decoded inside the module ---------------------------------- */

uint32_t cdm_video_codec(enum media_codec c)
{
	switch (c) {
	case MC_H264:
		return (uint32_t)cdm::kCodecH264;
	case MC_VP8:
		return (uint32_t)cdm::kCodecVp8;
	case MC_VP9:
		return (uint32_t)cdm::kCodecVp9;
	case MC_AV1:
		return (uint32_t)cdm::kCodecAv1;
	default:
		return (uint32_t)cdm::kUnknownVideoCodec;
	}
}

uint32_t cdm_video_profile(const struct media_track_info *info)
{
	if (info->codec != MC_H264)
		return (uint32_t)cdm::kProfileNotNeeded;
	switch (info->h264_profile) {
	case 66:
		return (uint32_t)cdm::kH264ProfileBaseline;
	case 77:
		return (uint32_t)cdm::kH264ProfileMain;
	case 88:
		return (uint32_t)cdm::kH264ProfileExtended;
	case 100:
		return (uint32_t)cdm::kH264ProfileHigh;
	case 110:
		return (uint32_t)cdm::kH264ProfileHigh10;
	case 122:
		return (uint32_t)cdm::kH264ProfileHigh422;
	case 244:
		return (uint32_t)cdm::kH264ProfileHigh444Predictive;
	default:
		return (uint32_t)cdm::kUnknownVideoCodecProfile;
	}
}

uint32_t cdm_video_scheme(const struct media_crypt *c)
{
	uint32_t s;

	if (c == NULL || c->scheme == 0)
		return (uint32_t)cdm::EncryptionScheme::kUnencrypted;
	s = scheme_of(c->scheme);
	return s == 0xffffffffu ?
		(uint32_t)cdm::EncryptionScheme::kUnencrypted : s;
}

struct VideoInitArg {
	EmeInstance *inst;
	uint8_t *config;
	uint32_t config_len;
	uint32_t codec, profile, scheme;
	int width, height;
	bool done, ok;
	uint32_t status;
};

void task_video_init(void *p)
{
	VideoInitArg *a = (VideoInitArg *)p;

	a->done = false;
	a->ok = false;
	a->status = 0xffffffffu;
	if (a->inst->cdm != NULL) {
		cdm::VideoDecoderConfig_2 cfg;
		cdm::Status st;

		if (a->inst->video_ready) {
			a->inst->cdm->DeinitializeDecoder(
				cdm::kStreamTypeVideo);
			a->inst->video_ready = false;
		}
		memset(&cfg, 0, sizeof(cfg));
		cfg.codec = (cdm::VideoCodec)a->codec;
		cfg.profile = (cdm::VideoCodecProfile)a->profile;
		cfg.format = cdm::kI420;
		cfg.coded_size.width = a->width;
		cfg.coded_size.height = a->height;
		cfg.extra_data = a->config;
		cfg.extra_data_size = a->config_len;
		cfg.encryption_scheme =
			(cdm::EncryptionScheme)a->scheme;
		st = a->inst->cdm->InitializeVideoDecoder(cfg);
		a->status = (uint32_t)st;
		if (st == cdm::kSuccess ||
		    st == cdm::kDeferredInitialization) {
			a->inst->video_ready = true;
			a->inst->video_w = a->width;
			a->inst->video_h = a->height;
			a->ok = true;
		}
	}
	eme_lock(&a->inst->svc->lock);
	a->done = true;
	eme_wake(&a->inst->svc->lock);
	eme_unlock(&a->inst->svc->lock);
}

struct VideoResetArg {
	EmeInstance *inst;
	bool close;
	bool done;
};

void task_video_reset(void *p)
{
	VideoResetArg *a = (VideoResetArg *)p;

	if (a->inst->cdm != NULL && a->inst->video_ready) {
		if (a->close) {
			a->inst->cdm->DeinitializeDecoder(
				cdm::kStreamTypeVideo);
			a->inst->video_ready = false;
		} else {
			a->inst->cdm->ResetDecoder(cdm::kStreamTypeVideo);
		}
	}
	eme_lock(&a->inst->svc->lock);
	a->done = true;
	eme_wake(&a->inst->svc->lock);
	eme_unlock(&a->inst->svc->lock);
}

struct VideoDecodeArg {
	EmeInstance *inst;
	const struct media_crypt *crypt;
	const uint8_t *data;
	uint32_t size;
	const uint8_t *iv;
	uint32_t iv_size;
	const uint8_t *subs;
	uint32_t n_subs;
	int64_t timestamp;
	bool done;
	int result;
	struct vita_cdm_frame frame;
};

uint8_t *copy_cdm_video_frame(cdm::VideoFrame *vf, int *w, int *h,
			      int64_t *ts)
{
	cdm::Buffer *b = vf->FrameBuffer();
	cdm::Size sz = vf->Size();
	cdm::VideoFormat fmt = vf->Format();
	int width = sz.width, height = sz.height;
	size_t ysize, uvsize, total;
	uint8_t *dst, *planes[3];
	uint32_t stride[3], off[3], i;
	int src[3];

	if (b == NULL || width <= 0 || height <= 0 ||
	    (width & 1) != 0 || (height & 1) != 0) {
		return NULL;
	}
	if (fmt != cdm::kI420 && fmt != cdm::kYv12)
		return NULL;
	ysize = (size_t)width * (size_t)height;
	uvsize = (size_t)(width / 2) * (size_t)(height / 2);
	if (ysize > 32u * 1024 * 1024 || uvsize > 16u * 1024 * 1024)
		return NULL;
	total = ysize + uvsize * 2;
	dst = (uint8_t *)malloc(total ? total : 1);
	if (dst == NULL)
		return NULL;
	for (i = 0; i < 3; i++) {
		off[i] = vf->PlaneOffset(i);
		stride[i] = vf->Stride(i);
	}
	planes[0] = dst;
	planes[1] = dst + ysize;
	planes[2] = dst + ysize + uvsize;
	if (fmt == cdm::kI420) {
		src[0] = 0;
		src[1] = 1;
		src[2] = 2;
	} else {
		src[0] = 0;
		src[1] = 2;
		src[2] = 1;
	}
	for (i = 0; i < 3; i++) {
		uint32_t sw = i == 0 ? (uint32_t)width : (uint32_t)width / 2;
		uint32_t sh = i == 0 ? (uint32_t)height :
			(uint32_t)height / 2;
		uint32_t s = src[i];
		uint32_t st = stride[s];
		uint32_t o = off[s];
		uint32_t y;

		if (st < sw || (uint64_t)o + (uint64_t)st * sh >
		    (uint64_t)b->Size()) {
			free(dst);
			return NULL;
		}
		for (y = 0; y < sh; y++) {
			memcpy(planes[i] + (size_t)y * sw,
			       b->Data() + o + (size_t)y * st, sw);
		}
	}
	*w = width;
	*h = height;
	*ts = vf->Timestamp();
	return dst;
}

void task_video_decode(void *p)
{
	VideoDecodeArg *d = (VideoDecodeArg *)p;
	cdm::InputBuffer_2 in;
	cdm::SubsampleEntry *subs = NULL;
	cdm::SubsampleEntry one;
	HostVideoFrame vf;
	cdm::Status st;
	uint32_t i, nsubs = 0;
	const uint8_t *iv = d->iv;
	uint32_t iv_size = d->iv_size;

	d->result = -1;
	memset(&d->frame, 0, sizeof(d->frame));
	if (d->inst->cdm == NULL || !d->inst->video_ready)
		goto done;
	if (d->data != NULL) {
		if (d->size == 0)
			goto done;
	}
	if (d->data != NULL && d->crypt != NULL) {
		if (d->iv_size == 0 && d->crypt->const_iv_size != 0) {
			iv = d->crypt->const_iv;
			iv_size = d->crypt->const_iv_size;
		}
		if (d->n_subs > 4096)
			goto done;
		if (d->n_subs > 0) {
			if (d->subs == NULL)
				goto done;
			subs = (cdm::SubsampleEntry *)malloc(sizeof(*subs) *
							     d->n_subs);
			if (subs == NULL)
				goto done;
			for (i = 0; i < d->n_subs; i++) {
				const uint8_t *q = d->subs + (size_t)i * 6;

				subs[i].clear_bytes =
					((uint32_t)q[0] << 8) | q[1];
				subs[i].cipher_bytes =
					((uint32_t)q[2] << 24) |
					((uint32_t)q[3] << 16) |
					((uint32_t)q[4] << 8) | q[5];
			}
			nsubs = d->n_subs;
		} else {
			one.clear_bytes = 0;
			one.cipher_bytes = d->size;
			subs = &one;
			nsubs = 1;
		}
	}
	memset(&in, 0, sizeof(in));
	if (d->data != NULL) {
		/* a clear sample has no more than this */
		in.data = d->data;
		in.data_size = d->size;
		in.encryption_scheme = cdm::EncryptionScheme::kUnencrypted;
		in.timestamp = d->timestamp;
	}
	if (d->data != NULL && d->crypt != NULL) {
		in.encryption_scheme =
			(cdm::EncryptionScheme)cdm_video_scheme(d->crypt);
		in.key_id = d->crypt->kid;
		in.key_id_size = 16;
		in.iv = iv;
		in.iv_size = iv_size;
		in.subsamples = subs;
		in.num_subsamples = nsubs;
		in.pattern.crypt_byte_block = d->crypt->crypt ?
			d->crypt->crypt : 1;
		in.pattern.skip_byte_block = d->crypt->skip;
	}
	st = d->inst->cdm->DecryptAndDecodeFrame(in, &vf);
	if (st == cdm::kSuccess) {
		int w = 0, h = 0;
		int64_t ts = 0;
		uint8_t *data = copy_cdm_video_frame(&vf, &w, &h, &ts);

		if (data != NULL) {
			size_t ysize = (size_t)w * (size_t)h;
			size_t uvsize = (size_t)(w / 2) * (size_t)(h / 2);

			d->frame.data = data;
			d->frame.size = (uint32_t)(ysize + uvsize * 2);
			d->frame.width = w;
			d->frame.height = h;
			d->frame.stride[0] = (uint32_t)w;
			d->frame.stride[1] = (uint32_t)w / 2;
			d->frame.stride[2] = (uint32_t)w / 2;
			d->frame.offset[0] = 0;
			d->frame.offset[1] = (uint32_t)ysize;
			d->frame.offset[2] = (uint32_t)(ysize + uvsize);
			d->frame.timestamp = ts != 0 ? ts :
				(d->data != NULL ? d->timestamp : 0);
			d->result = 1;
		}
	} else if (st == cdm::kNeedMoreData) {
		d->result = 0;
	} else {
		static unsigned int logged;

		if (logged < 8) {
			logged++;
			cdm_log("cdm: Widevine decode failed: status %u, "
				"%u bytes, %lld us", (unsigned)st,
				(unsigned)d->size, (long long)d->timestamp);
		}
		d->result = -1;
	}
	if (subs != NULL && subs != &one)
		free(subs);
done:
	eme_lock(&d->inst->svc->lock);
	d->done = true;
	eme_wake(&d->inst->svc->lock);
	eme_unlock(&d->inst->svc->lock);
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
	EmeMessage *all = sess->msg_head, *m = all;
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
	free_messages(all);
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

void put_session_id(EmeSession *sess, struct vita_cdm_result *out)
{
	out->session_id = (char *)malloc(sess->id_len + 1);
	if (out->session_id == NULL)
		return;
	memcpy(out->session_id, sess->id, sess->id_len);
	out->session_id[sess->id_len] = '\0';
	out->session_id_len = sess->id_len;
}

void take_expiration_locked(EmeSession *sess, struct vita_cdm_result *out)
{
	if (sess == NULL)
		return;
	out->has_expiration = sess->has_expiration;
	out->expiration = sess->expiration;
	sess->reported_expiry_gen = sess->expiry_gen;
}

void finalize_generate_op_locked(EmeOp *op)
{
	if (op == NULL || op->done || op->sess == NULL ||
	    !op->got_session || op->sess->n_msgs == 0)
		return;
	op->res.ok = true;
	put_session_id(op->sess, &op->res);
	take_messages_locked(op->sess, &op->res);
	take_expiration_locked(op->sess, &op->res);
	op->done = true;
}

void finalize_update_op_locked(EmeOp *op)
{
	if (op == NULL || op->done)
		return;
	op->res.ok = true;
	if (op->sess != NULL) {
		put_session_id(op->sess, &op->res);
		take_keys_locked(op->sess, &op->res);
		op->sess->reported_keys_gen = op->sess->keys_gen;
		take_expiration_locked(op->sess, &op->res);
	}
	op->done = true;
}

void op_update_timeout(void *p)
{
	OpTimerArg *a = (OpTimerArg *)p;
	EmeInstance *inst = a->inst;
	uint32_t promise_id = a->promise_id;
	EmeService *s;
	EmeOp *op;

	free(a);
	if (inst == NULL)
		return;
	s = inst->svc;
	eme_lock(&s->lock);
	op = find_op_locked(inst, promise_id);
	if (op != NULL && !op->done && op->kind == EME_OP_UPDATE &&
	    op->promise_resolved)
		finalize_update_op_locked(op);
	eme_wake(&s->lock);
	eme_unlock(&s->lock);
}

EmeOp *new_op(EmeInstance *inst, int kind, uint32_t *opid,
	      uint32_t *promise_id)
{
	EmeOp *op = (EmeOp *)calloc(1, sizeof(*op));

	if (op == NULL)
		return NULL;
	eme_lock(&inst->svc->lock);
	op->id = ++inst->next_op;
	op->promise_id = ++inst->next_promise;
	op->kind = kind;
	op->next = inst->ops;
	inst->ops = op;
	*opid = op->id;
	*promise_id = op->promise_id;
	eme_unlock(&inst->svc->lock);
	return op;
}

/* an operation whose task could not be posted: the page hears so */
void refuse_op(EmeInstance *inst, uint32_t promise_id)
{
	static const char why[] = "out of memory";

	eme_lock(&inst->svc->lock);
	reject_op_locked(find_op_locked(inst, promise_id), 2, 0, why,
			 sizeof(why) - 1);
	eme_unlock(&inst->svc->lock);
}

} /* namespace */

/* ---- C API ------------------------------------------------------------ */

extern "C" {

bool vita_cdm_widevine_available(void)
{
	struct stat st;

	return stat(WIDEVINE_MODULE_PATH, &st) == 0 && st.st_size > 0;
}

int vita_cdm_media_keys_new(bool persistent_state, uint32_t *op)
{
	EmeService *s = get_service();
	EmeInstance *inst;
	CreateInstArg *arg, *late;
	int handle;

	*op = 0;
	if (s == NULL)
		return 0;
	inst = (EmeInstance *)calloc(1, sizeof(*inst));
	arg = (CreateInstArg *)malloc(sizeof(*arg));
	late = (CreateInstArg *)malloc(sizeof(*late));
	if (inst == NULL || arg == NULL || late == NULL)
		goto none;
	inst->svc = s;
	inst->next_promise = 1000;
	inst->persistent_state = persistent_state;
	if (new_op(inst, EME_OP_CREATE, op, &inst->create_promise) == NULL)
		goto none;
	arg->inst = inst;
	late->inst = inst;
	eme_lock(&s->lock);
	handle = ++s->next_handle;
	inst->handle = handle;
	inst->next = s->instances;
	s->instances = inst;
	eme_unlock(&s->lock);
	if (!post_task(s, task_create_instance, arg, 0)) {
		free(arg);
		free(late);
		eme_lock(&s->lock);
		finish_create_locked(inst, false,
				     "Widevine could not be asked");
		eme_unlock(&s->lock);
		return handle;
	}
	/* a module that never answers is given up */
	if (!post_task(s, task_create_timeout, late, now_ms() + 60000))
		free(late);
	return handle;
none:
	free(inst);
	free(arg);
	free(late);
	return 0;
}

void vita_cdm_media_keys_free(int mk)
{
	EmeService *s = eme_service;
	EmeInstance **at, *inst;

	if (s == NULL || mk <= 0)
		return;
	eme_lock(&s->lock);
	for (at = &s->instances; *at != NULL && (*at)->handle != mk;
	     at = &(*at)->next)
		;
	inst = *at;
	if (inst != NULL)
		*at = inst->next;
	eme_unlock(&s->lock);
	/* after what was asked of it before; Destroy() is the module's
	 * thread's to call, as every call is */
	if (inst == NULL || post_task(s, task_destroy_instance, inst, 0))
		return;
	if (s->failed)
		task_destroy_instance(inst);	/* no module was in it */
	else
		cdm_log("cdm: a Widevine instance could not be let go");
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

bool vita_cdm_generate(int mk, bool persistent_license,
		       const char *init_type, const uint8_t *init,
		       uint32_t init_len, struct vita_cdm_result *out)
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
	arg->session_type = persistent_license ? cdm::kPersistentLicense :
		cdm::kTemporary;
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
		put_session_id(sess, out);
		if (out->session_id == NULL) {
			eme_unlock(&s->lock);
			set_error(out, "out of memory");
			return false;
		}
		take_messages_locked(sess, out);
		take_expiration_locked(sess, out);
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
	if (sess != NULL)
		sess->reported_keys_gen = sess->keys_gen;
	take_expiration_locked(sess, out);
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

bool vita_cdm_load(int mk, const char *sid, uint32_t sid_len,
		   struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeSession *sess;
	EmeWait wait;
	LoadArg *arg;
	uint32_t promise_id;
	int64_t until, grace;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL) {
		set_error(out, "no Widevine instance");
		return false;
	}
	if (sid == NULL || sid_len == 0 || sid_len > 255) {
		set_error(out, "bad session");
		return false;
	}
	arg = (LoadArg *)malloc(sizeof(*arg));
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
	wait.kind = EME_WAIT_LOAD;
	eme_lock(&s->lock);
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	post_task(s, task_load, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 120000;
	while (!wait.resolved && !wait.rejected && now_ms() < until)
		wait_until(&s->lock, until);
	if (wait.rejected) {
		out->ok = false;
		out->exception = wait.exception;
		out->system_code = wait.system_code;
		snprintf(out->error, sizeof(out->error), "%s",
			 wait.error[0] ? wait.error : "rejected");
		goto unlink;
	}
	if (!wait.resolved) {
		set_error(out, "the module did not answer the load");
		goto unlink;
	}
	out->ok = true;
	if (wait.not_found || !wait.got_session) {
		out->not_found = true;
		goto unlink;
	}
	sess = find_session_locked(inst, sid, sid_len, false);
	if (sess == NULL) {
		out->not_found = true;
		goto unlink;
	}
	/* A loaded persistent session may report its keys just after the
	 * promise; give that callback a moment, as update does. */
	grace = now_ms() + 500;
	while (!wait.rejected && sess->keys_gen == 0 && now_ms() < grace) {
		wait_until(&s->lock, grace);
		sess = find_session_locked(inst, sid, sid_len, false);
		if (sess == NULL)
			break;
	}
	if (sess != NULL) {
		put_session_id(sess, out);
		take_keys_locked(sess, out);
		sess->reported_keys_gen = sess->keys_gen;
		take_expiration_locked(sess, out);
	}
unlink:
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
	eme_unlock(&s->lock);
	return out->ok;
}

bool vita_cdm_remove(int mk, const char *sid, uint32_t sid_len,
		     struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeWait wait;
	RemoveArg *arg;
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
	arg = (RemoveArg *)malloc(sizeof(*arg));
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
	wait.kind = EME_WAIT_REMOVE;
	eme_lock(&s->lock);
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	post_task(s, task_remove, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 30000;
	while (!wait.resolved && !wait.rejected && now_ms() < until)
		wait_until(&s->lock, until);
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
		set_error(out, "the module did not answer the remove");
		eme_unlock(&s->lock);
		return false;
	}
	eme_unlock(&s->lock);
	out->ok = true;
	return true;
}

bool vita_cdm_set_server_certificate(int mk, const uint8_t *cert,
				     uint32_t cert_len,
				     struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeWait wait;
	CertArg *arg;
	uint32_t promise_id;
	int64_t until;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL) {
		set_error(out, "no Widevine instance");
		return false;
	}
	if (cert == NULL || cert_len == 0 || cert_len > (4u << 20)) {
		set_error(out, "bad certificate");
		return false;
	}
	arg = (CertArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return false;
	arg->data = copy_bytes(cert, cert_len);
	if (arg->data == NULL) {
		free(arg);
		return false;
	}
	memset(&wait, 0, sizeof(wait));
	wait.inst = inst;
	wait.kind = EME_WAIT_CERT;
	eme_lock(&s->lock);
	wait.promise_id = promise_id = ++inst->next_promise;
	wait.next = inst->waits;
	inst->waits = &wait;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	arg->len = cert_len;
	post_task(s, task_set_cert, arg, 0);

	eme_lock(&s->lock);
	until = now_ms() + 30000;
	while (!wait.resolved && !wait.rejected && now_ms() < until)
		wait_until(&s->lock, until);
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
		set_error(out, "the module did not answer the certificate");
		eme_unlock(&s->lock);
		return false;
	}
	eme_unlock(&s->lock);
	out->ok = true;
	return true;
}

bool vita_cdm_key_usable(int mk, const uint8_t kid[16])
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeSession *sess;
	bool found = false;

	if (s == NULL || kid == NULL ||
	    (inst = find_instance(s, mk)) == NULL)
		return false;
	eme_lock(&s->lock);
	for (sess = inst->sessions; sess != NULL && !found;
	     sess = sess->next) {
		uint32_t i;

		if (sess->closed)
			continue;
		for (i = 0; i < sess->n_keys; i++) {
			if (sess->keys[i].kid_len == 16 &&
			    memcmp(sess->keys[i].kid, kid, 16) == 0 &&
			    sess->keys[i].status == cdm::kUsable) {
				found = true;
				break;
			}
		}
	}
	eme_unlock(&s->lock);
	return found;
}

uint32_t vita_cdm_start_generate(int mk, bool persistent_license,
				 const char *init_type, const uint8_t *init,
				 uint32_t init_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	GenArg *arg;
	EmeOp *op;
	cdm::InitDataType type;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || (inst = find_instance(s, mk)) == NULL)
		return 0;
	if (init_type != NULL && strcmp(init_type, "keyids") == 0)
		type = cdm::kKeyIds;
	else if (init_type != NULL && strcmp(init_type, "cenc") == 0)
		type = cdm::kCenc;
	else
		return 0;
	if (init == NULL || init_len == 0 || init_len > (4u << 20))
		return 0;
	arg = (GenArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->data = copy_bytes(init, init_len);
	if (arg->data == NULL) {
		free(arg);
		return 0;
	}
	op = new_op(inst, EME_OP_GENERATE, &opid, &promise_id);
	if (op == NULL) {
		free(arg->data);
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	arg->session_type = persistent_license ? cdm::kPersistentLicense :
		cdm::kTemporary;
	arg->type = type;
	arg->len = init_len;
	if (!post_task(s, task_generate, arg, 0)) {
		free(arg->data);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_update(int mk, const char *sid, uint32_t sid_len,
			       const uint8_t *response,
			       uint32_t response_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeSession *sess;
	UpdateArg *arg;
	EmeOp *op;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || sid == NULL || sid_len == 0 || response == NULL ||
	    response_len == 0 || response_len > (8u << 20) ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (UpdateArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	arg->data = copy_bytes(response, response_len);
	if (arg->sid == NULL || arg->data == NULL) {
		free(arg->sid);
		free(arg->data);
		free(arg);
		return 0;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	arg->len = response_len;
	op = new_op(inst, EME_OP_UPDATE, &opid, &promise_id);
	if (op == NULL) {
		free(arg->sid);
		free(arg->data);
		free(arg);
		return 0;
	}
	eme_lock(&s->lock);
	sess = find_session_locked(inst, sid, sid_len, false);
	op->sess = sess;
	op->keys_base = sess != NULL ? sess->keys_gen : 0;
	eme_unlock(&s->lock);
	arg->inst = inst;
	arg->promise_id = promise_id;
	if (!post_task(s, task_update, arg, 0)) {
		free(arg->sid);
		free(arg->data);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_close(int mk, const char *sid, uint32_t sid_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	CloseArg *arg;
	EmeOp *op;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || sid == NULL || sid_len == 0 ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (CloseArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	if (arg->sid == NULL) {
		free(arg);
		return 0;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	op = new_op(inst, EME_OP_CLOSE, &opid, &promise_id);
	if (op == NULL) {
		free(arg->sid);
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	if (!post_task(s, task_close, arg, 0)) {
		free(arg->sid);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_set_server_certificate(int mk, const uint8_t *cert,
					       uint32_t cert_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	CertArg *arg;
	EmeOp *op;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || cert == NULL || cert_len == 0 ||
	    cert_len > (4u << 20) ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (CertArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->data = copy_bytes(cert, cert_len);
	if (arg->data == NULL) {
		free(arg);
		return 0;
	}
	op = new_op(inst, EME_OP_CERT, &opid, &promise_id);
	if (op == NULL) {
		free(arg->data);
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	arg->len = cert_len;
	if (!post_task(s, task_set_cert, arg, 0)) {
		free(arg->data);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_policy(int mk, uint32_t hdcp)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	PolicyArg *arg;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || hdcp > (uint32_t)cdm::kHdcpVersion2_3 ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (PolicyArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	if (new_op(inst, EME_OP_POLICY, &opid, &promise_id) == NULL) {
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	arg->hdcp = hdcp;
	if (!post_task(s, task_policy, arg, 0)) {
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_load(int mk, const char *sid, uint32_t sid_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	LoadArg *arg;
	EmeOp *op;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || sid == NULL || sid_len == 0 || sid_len > 255 ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (LoadArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	if (arg->sid == NULL) {
		free(arg);
		return 0;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	op = new_op(inst, EME_OP_LOAD, &opid, &promise_id);
	if (op == NULL) {
		free(arg->sid);
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	if (!post_task(s, task_load, arg, 0)) {
		free(arg->sid);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

uint32_t vita_cdm_start_remove(int mk, const char *sid, uint32_t sid_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	RemoveArg *arg;
	EmeOp *op;
	uint32_t opid = 0, promise_id = 0;

	if (s == NULL || sid == NULL || sid_len == 0 ||
	    (inst = find_instance(s, mk)) == NULL)
		return 0;
	arg = (RemoveArg *)malloc(sizeof(*arg));
	if (arg == NULL)
		return 0;
	memset(arg, 0, sizeof(*arg));
	arg->sid = (char *)malloc(sid_len + 1);
	if (arg->sid == NULL) {
		free(arg);
		return 0;
	}
	memcpy(arg->sid, sid, sid_len);
	arg->sid[sid_len] = '\0';
	arg->sid_len = sid_len;
	op = new_op(inst, EME_OP_REMOVE, &opid, &promise_id);
	if (op == NULL) {
		free(arg->sid);
		free(arg);
		return 0;
	}
	arg->inst = inst;
	arg->promise_id = promise_id;
	if (!post_task(s, task_remove, arg, 0)) {
		free(arg->sid);
		free(arg);
		refuse_op(inst, promise_id);
	}
	return opid;
}

bool vita_cdm_poll(int mk, struct vita_cdm_result *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	EmeSession *sess;
	EmeOp **pp;

	memset(out, 0, sizeof(*out));
	if (s == NULL || (inst = find_instance(s, mk)) == NULL)
		return false;
	eme_lock(&s->lock);
	for (pp = &inst->ops; *pp != NULL; ) {
		EmeOp *op = *pp;

		if (!op->done) {
			pp = &op->next;
			continue;
		}
		*pp = op->next;
		{
			bool op_ok = op->res.ok;

			*out = op->res;
			memset(&op->res, 0, sizeof(op->res));
			out->ok = true;
			out->event = VITA_CDM_EVENT_OP;
			out->op_id = op->id;
			out->op_ok = op_ok;
		}
		free(op);
		eme_unlock(&s->lock);
		return true;
	}
	for (sess = inst->sessions; sess != NULL; sess = sess->next) {
		if (sess->n_msgs > 0) {
			out->ok = true;
			out->event = VITA_CDM_EVENT_MESSAGE;
			put_session_id(sess, out);
			take_messages_locked(sess, out);
			eme_unlock(&s->lock);
			return true;
		}
		if (sess->closed) {
			out->ok = true;
			out->event = VITA_CDM_EVENT_CLOSED;
			put_session_id(sess, out);
			drop_session_locked(inst, sess);
			eme_unlock(&s->lock);
			return true;
		}
		if (sess->keys_gen != sess->reported_keys_gen) {
			sess->reported_keys_gen = sess->keys_gen;
			out->ok = true;
			out->event = VITA_CDM_EVENT_KEYS;
			put_session_id(sess, out);
			take_keys_locked(sess, out);
			eme_unlock(&s->lock);
			return true;
		}
		if (sess->expiry_gen != sess->reported_expiry_gen) {
			out->ok = true;
			out->event = VITA_CDM_EVENT_EXPIRATION;
			put_session_id(sess, out);
			take_expiration_locked(sess, out);
			eme_unlock(&s->lock);
			return true;
		}
	}
	eme_unlock(&s->lock);
	return false;
}

bool vita_cdm_video_open(int mk, const struct media_track_info *info,
			 char *why, size_t why_len)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	VideoInitArg a;
	uint8_t *cfg = NULL;

	if (why != NULL && why_len > 0)
		why[0] = '\0';
	if (s == NULL || info == NULL ||
	    (inst = find_instance(s, mk)) == NULL) {
		if (why != NULL)
			snprintf(why, why_len, "no Widevine instance");
		return false;
	}
	if (info->codec != MC_H264) {
		if (why != NULL)
			snprintf(why, why_len, "the CDM video decoder is for H.264");
		return false;
	}
	if (info->config != NULL && info->config_len > 0) {
		cfg = copy_bytes(info->config, info->config_len);
		if (cfg == NULL) {
			if (why != NULL)
				snprintf(why, why_len, "out of memory");
			return false;
		}
	}
	memset(&a, 0, sizeof(a));
	a.inst = inst;
	a.config = cfg;
	a.config_len = info->config_len;
	a.codec = cdm_video_codec(info->codec);
	a.profile = cdm_video_profile(info);
	a.scheme = cdm_video_scheme(&info->crypt);
	a.width = info->width;
	a.height = info->height;
	if (!post_task(s, task_video_init, &a, 0)) {
		free(cfg);
		if (why != NULL)
			snprintf(why, why_len, "out of memory");
		return false;
	}
	eme_lock(&s->lock);
	while (!a.done)
		wait_until(&s->lock, now_ms() + 1000);
	eme_unlock(&s->lock);
	free(cfg);
	if (!a.ok) {
		if (why != NULL)
			snprintf(why, why_len,
				 "the CDM video decoder would not open (status %u)",
				 (unsigned)a.status);
		return false;
	}
	cdm_log("cdm: Widevine opened its video decoder for %dx%d",
		info->width, info->height);
	return true;
}

int vita_cdm_video_decode(int mk, const struct media_crypt *crypt,
			  const uint8_t *data, uint32_t size,
			  const uint8_t *iv, uint32_t iv_size,
			  const uint8_t *subs, uint32_t n_subs,
			  int64_t timestamp, struct vita_cdm_frame *out)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	VideoDecodeArg d;

	if (out != NULL)
		memset(out, 0, sizeof(*out));
	if (out == NULL || s == NULL ||
	    (inst = find_instance(s, mk)) == NULL)
		return -1;
	memset(&d, 0, sizeof(d));
	d.inst = inst;
	d.crypt = crypt;
	d.data = data;
	d.size = size;
	d.iv = iv;
	d.iv_size = iv_size;
	d.subs = subs;
	d.n_subs = n_subs;
	d.timestamp = timestamp;
	if (!post_task(s, task_video_decode, &d, 0))
		return -1;
	eme_lock(&s->lock);
	while (!d.done)
		wait_until(&s->lock, now_ms() + 1000);
	eme_unlock(&s->lock);
	if (d.result == 1)
		*out = d.frame;
	return d.result;
}

void vita_cdm_video_reset(int mk)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	VideoResetArg a;

	if (s == NULL || (inst = find_instance(s, mk)) == NULL)
		return;
	memset(&a, 0, sizeof(a));
	a.inst = inst;
	if (!post_task(s, task_video_reset, &a, 0))
		return;
	eme_lock(&s->lock);
	while (!a.done)
		wait_until(&s->lock, now_ms() + 1000);
	eme_unlock(&s->lock);
}

void vita_cdm_video_close(int mk)
{
	EmeService *s = eme_service;
	EmeInstance *inst;
	VideoResetArg a;

	if (s == NULL || (inst = find_instance(s, mk)) == NULL)
		return;
	memset(&a, 0, sizeof(a));
	a.inst = inst;
	a.close = true;
	if (!post_task(s, task_video_reset, &a, 0))
		return;
	eme_lock(&s->lock);
	while (!a.done)
		wait_until(&s->lock, now_ms() + 1000);
	eme_unlock(&s->lock);
}

void vita_cdm_frame_free(struct vita_cdm_frame *f)
{
	if (f == NULL)
		return;
	free(f->data);
	memset(f, 0, sizeof(*f));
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
	if (!post_task(s, task_decrypt, &arg, 0))
		return false;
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
