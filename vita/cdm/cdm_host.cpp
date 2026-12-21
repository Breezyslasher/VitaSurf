/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The host a content decryption module is given (VitaSurf); see
 * cdm_host.h. C++ only for the interface's virtual classes: no
 * exceptions, no run-time types, no standard library but placement new.
 *
 * The module's thread runs a loop of tasks and timers: everything the
 * module is asked is a task there, and each call it makes to the host
 * (a promise settled, a session's message, a timer, a file) is answered
 * there, the module's files asynchronously as the interface has it.
 * What the host tells the module of the system is so: no platform
 * challenge (this is not Chrome OS), no storage ID, an internal display
 * without output protection.
 */

#include <new>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#endif

#include "api/content_decryption_module.h"

extern "C" {
#include "cdm_host.h"
#include "cdm_log.h"
#if defined(__arm__)
#include "elf_arm.h"
#include "glibc_shim.h"
#else
#include <dlfcn.h>
#endif
}

namespace {

/* ---- the module ---- */
typedef void (*init_module_fn)();
typedef void (*deinit_module_fn)();
typedef void *(*create_instance_fn)(int, const char *, uint32_t,
				    GetCdmHostFunc, void *);
typedef const char *(*version_fn)();

struct Module {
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

bool module_open(Module *m, const char *path)
{
	char err[160];

	memset(m, 0, sizeof(*m));
	err[0] = '\0';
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
	cdm_log("cdm: its entry points: InitializeCdmModule_4 %s, "
		"CreateCdmInstance %s, GetCdmVersion %s, "
		"DeinitializeCdmModule %s", m->init ? "had" : "missing",
		m->create ? "had" : "missing", m->version ? "had" : "missing",
		m->deinit ? "had" : "missing");
	return m->create != NULL;
}

/* ---- time ---- */
int64_t now_ms()
{
#ifdef __vita__
	return (int64_t)(sceKernelGetProcessTimeWide() / 1000);
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

double wall_seconds()
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (double)tv.tv_sec + tv.tv_usec / 1e6;
}

/* ---- buffers ---- */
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

/* ---- the loop ---- */
struct Task {
	void (*fn)(void *);
	void *arg;
	int64_t due;		/* 0 for at once */
	Task *next;
};

struct Core;

/* the module's files, under the store directory, one per name */
class File : public cdm::FileIO {
public:
	File(Core *core, cdm::FileIOClient *client) : core_(core),
		client_(client), path_{0}, open_(false), data_(NULL), size_(0),
		status_(cdm::FileIOClient::Status::kError) {}
	void Open(const char *name, uint32_t size) override;
	void Read() override;
	void Write(const uint8_t *data, uint32_t size) override;
	void Close() override { this->~File(); free(this); }
	Core *core_;
	cdm::FileIOClient *client_;
	char path_[256];
	bool open_;
	/* what a task hands back */
	uint8_t *data_;
	uint32_t size_;
	cdm::FileIOClient::Status status_;
};

struct Core {
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t cond;
	Task *tasks;
	Module module;
	cdm::ContentDecryptionModule_11 *cdm;
	int version;
	struct vita_cdm_test test;
	/* the test's progress */
	bool done, passed, initialised, init_answered;
	char session[64];
	bool message_seen, keys_seen, update_answered;
	uint32_t failures;
};

Core *core_now;

void post_at(Core *c, void (*fn)(void *), void *arg, int64_t due)
{
	Task *t = (Task *)malloc(sizeof(Task));
	Task **at;

	if (t == NULL)
		return;
	t->fn = fn;
	t->arg = arg;
	t->due = due;
	pthread_mutex_lock(&c->lock);
	for (at = &c->tasks; *at != NULL && (*at)->due <= due; at = &(*at)->next)
		;
	t->next = *at;
	*at = t;
	pthread_cond_signal(&c->cond);
	pthread_mutex_unlock(&c->lock);
}

void post(Core *c, void (*fn)(void *), void *arg)
{
	post_at(c, fn, arg, 0);
}

/* run tasks until there are none due within the time given */
void run_until(Core *c, int64_t until)
{
	for (;;) {
		Task *t;
		int64_t now = now_ms();

		if (now >= until)
			return;
		pthread_mutex_lock(&c->lock);
		t = c->tasks;
		if (t == NULL || t->due > now) {
			int64_t wait = (t ? t->due : until) - now;
			struct timespec ts;
			struct timeval tv;
			int64_t ns;

			if (wait > until - now)
				wait = until - now;
			if (wait > 50)
				wait = 50;
			gettimeofday(&tv, NULL);
			ns = (int64_t)tv.tv_usec * 1000 + wait * 1000000;
			ts.tv_sec = tv.tv_sec + (time_t)(ns / 1000000000);
			ts.tv_nsec = (long)(ns % 1000000000);
			pthread_cond_timedwait(&c->cond, &c->lock, &ts);
			pthread_mutex_unlock(&c->lock);
			continue;
		}
		c->tasks = t->next;
		pthread_mutex_unlock(&c->lock);
		t->fn(t->arg);
		free(t);
	}
}

void File::Open(const char *name, uint32_t size)
{
	char n[96];
	unsigned int i, k = 0;

	for (i = 0; i < size && k + 1 < sizeof(n); i++) {
		char ch = name[i];
		/* the name as a file name, nothing that climbs out */
		n[k++] = (ch == '/' || ch == '\\' || ch == ':') ? '_' : ch;
	}
	n[k] = '\0';
	if (k == 0 || n[0] == '.') {
		status_ = cdm::FileIOClient::Status::kError;
	} else {
		snprintf(path_, sizeof(path_), "%s/%s", core_->test.store, n);
		open_ = true;
		status_ = cdm::FileIOClient::Status::kSuccess;
	}
	cdm_log("cdm: the module opened its file %s", k ? n : "(no name)");
	post(core_, [](void *p) {
		File *f = (File *)p;
		f->client_->OnOpenComplete(f->status_);
	}, this);
}

void File::Read()
{
	FILE *fp = open_ ? fopen(path_, "rb") : NULL;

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
			    fread(data_, 1, (size_t)len, fp) == (size_t)len)
				size_ = (uint32_t)len;
		}
		fclose(fp);
	}
	cdm_log("cdm: the module read its file: %u bytes", (unsigned int)size_);
	post(core_, [](void *p) {
		File *f = (File *)p;
		uint8_t *d = f->data_;

		f->data_ = NULL;
		f->client_->OnReadComplete(f->status_, d, f->size_);
		free(d);
	}, this);
}

void File::Write(const uint8_t *data, uint32_t size)
{
	status_ = cdm::FileIOClient::Status::kError;
	if (open_) {
		char tmp[264];
		FILE *fp;

		snprintf(tmp, sizeof(tmp), "%s.new", path_);
		if (size == 0) {
			remove(path_);
			status_ = cdm::FileIOClient::Status::kSuccess;
		} else if ((fp = fopen(tmp, "wb")) != NULL) {
			bool ok = fwrite(data, 1, size, fp) == size;

			fclose(fp);
			remove(path_);
			if (ok && rename(tmp, path_) == 0)
				status_ = cdm::FileIOClient::Status::kSuccess;
		}
	}
	cdm_log("cdm: the module wrote its file: %u bytes, %s",
		(unsigned int)size,
		status_ == cdm::FileIOClient::Status::kSuccess ? "kept" : "failed");
	post(core_, [](void *p) {
		File *f = (File *)p;
		f->client_->OnWriteComplete(f->status_);
	}, this);
}

const char *exception_name(cdm::Exception e)
{
	switch (e) {
	case cdm::kExceptionTypeError: return "TypeError";
	case cdm::kExceptionNotSupportedError: return "NotSupportedError";
	case cdm::kExceptionInvalidStateError: return "InvalidStateError";
	case cdm::kExceptionQuotaExceededError: return "QuotaExceededError";
	default: return "an exception";
	}
}

const char *message_name(cdm::MessageType t)
{
	switch (t) {
	case cdm::kLicenseRequest: return "a licence request";
	case cdm::kLicenseRenewal: return "a licence renewal";
	case cdm::kLicenseRelease: return "a licence release";
	case cdm::kIndividualizationRequest: return "an individualisation request";
	default: return "a message";
	}
}

void next_step(Core *c);
void finish(Core *c, bool ok);

/* the host's answers, one body for both versions of the interface */
#define HOST_METHODS                                                         \
	cdm::Buffer *Allocate(uint32_t capacity) override {                  \
		void *p = malloc(sizeof(HostBuffer));                        \
		HostBuffer *b;                                               \
		if (p == NULL) return NULL;                                  \
		b = new (p) HostBuffer(capacity);                            \
		if (!b->ok()) { b->Destroy(); return NULL; }                 \
		return b;                                                    \
	}                                                                    \
	void SetTimer(int64_t delay_ms, void *context) override {           \
		struct T { Core *c; void *ctx; };                            \
		T *t = (T *)malloc(sizeof(T));                               \
		if (t == NULL) return;                                       \
		t->c = core_;                                                \
		t->ctx = context;                                            \
		post_at(core_, [](void *p) {                                 \
			T *tt = (T *)p;                                      \
			Core *cc = tt->c;                                    \
			void *cx = tt->ctx;                                  \
			free(tt);                                            \
			if (cc->cdm) cc->cdm->TimerExpired(cx);              \
		}, t, now_ms() + (delay_ms > 0 ? delay_ms : 0));             \
	}                                                                    \
	cdm::Time GetCurrentWallTime() override { return wall_seconds(); }   \
	void OnInitialized(bool success) override {                         \
		core_->init_answered = true;                                 \
		core_->initialised = success;                                \
		cdm_log("cdm: the instance %s",                              \
			success ? "is initialised" : "refused to initialise"); \
		post(core_, [](void *p) { next_step((Core *)p); }, core_);   \
	}                                                                    \
	void OnResolveKeyStatusPromise(uint32_t id,                          \
				       cdm::KeyStatus s) override {          \
		cdm_log("cdm: promise %u: a key status %u", (unsigned)id,     \
			(unsigned)s);                                        \
	}                                                                    \
	void OnResolveNewSessionPromise(uint32_t id, const char *sid,       \
					uint32_t n) override {               \
		snprintf(core_->session, sizeof(core_->session), "%.*s",     \
			 (int)n, sid);                                       \
		cdm_log("cdm: promise %u: a session (%u characters)",        \
			(unsigned)id, (unsigned)n);                          \
	}                                                                    \
	void OnResolvePromise(uint32_t id) override {                       \
		cdm_log("cdm: promise %u resolved", (unsigned)id);           \
		if (id == 3) {                                               \
			core_->update_answered = true;                       \
			post(core_, [](void *p) { next_step((Core *)p); },   \
			     core_);                                         \
		}                                                            \
	}                                                                    \
	void OnRejectPromise(uint32_t id, cdm::Exception e, uint32_t code,   \
			     const char *msg, uint32_t n) override {         \
		cdm_log("cdm: promise %u rejected: %s, system code %u: %.*s", \
			(unsigned)id, exception_name(e), (unsigned)code,     \
			(int)(n > 80 ? 80 : n), msg ? msg : "");             \
		core_->failures++;                                           \
		finish(core_, false);                                        \
	}                                                                    \
	void OnSessionMessage(const char *sid, uint32_t sn,                  \
			      cdm::MessageType t, const char *m,             \
			      uint32_t n) override {                         \
		(void)m;                                                     \
		cdm_log("cdm: session (%u characters) sent %s of %u bytes",  \
			(unsigned)sn, message_name(t), (unsigned)n);         \
		(void)sid;                                                   \
		core_->message_seen = true;                                  \
		post(core_, [](void *p) { next_step((Core *)p); }, core_);   \
	}                                                                    \
	void OnSessionKeysChange(const char *sid, uint32_t sn, bool more,    \
				 const cdm::KeyInformation *k,               \
				 uint32_t count) override {                  \
		uint32_t i, usable = 0;                                      \
		(void)sid; (void)sn; (void)more;                             \
		for (i = 0; i < count; i++)                                  \
			if (k[i].status == cdm::kUsable) usable++;           \
		cdm_log("cdm: the session has %u keys, %u usable",           \
			(unsigned)count, (unsigned)usable);                  \
		core_->keys_seen = usable > 0;                               \
	}                                                                    \
	void OnExpirationChange(const char *sid, uint32_t sn,                \
				cdm::Time t) override {                      \
		(void)sid; (void)sn; (void)t;                                \
	}                                                                    \
	void OnSessionClosed(const char *sid, uint32_t sn) override {       \
		(void)sid;                                                   \
		cdm_log("cdm: a session (%u characters) closed", (unsigned)sn); \
	}                                                                    \
	void SendPlatformChallenge(const char *sv, uint32_t svn,             \
				   const char *ch, uint32_t chn) override {  \
		(void)sv; (void)svn; (void)ch;                               \
		cdm_log("cdm: the module asked for a platform challenge "    \
			"(%u bytes), which this platform does not answer",   \
			(unsigned)chn);                                      \
		post(core_, [](void *p) {                                    \
			Core *cc = (Core *)p;                                \
			cdm::PlatformChallengeResponse r;                    \
			memset(&r, 0, sizeof(r));                            \
			if (cc->cdm) cc->cdm->OnPlatformChallengeResponse(r); \
		}, core_);                                                   \
	}                                                                    \
	void EnableOutputProtection(uint32_t mask) override {               \
		cdm_log("cdm: the module asked for output protection 0x%x",  \
			(unsigned)mask);                                     \
	}                                                                    \
	void QueryOutputProtectionStatus() override {                       \
		post(core_, [](void *p) {                                    \
			Core *cc = (Core *)p;                                \
			/* the console's own screen, with no protection */  \
			if (cc->cdm) cc->cdm->OnQueryOutputProtectionStatus( \
				cdm::kQuerySucceeded, cdm::kLinkTypeInternal, \
				cdm::kProtectionNone);                       \
		}, core_);                                                   \
	}                                                                    \
	void OnDeferredInitializationDone(cdm::StreamType t,                 \
					  cdm::Status s) override {          \
		cdm_log("cdm: a decoder's deferred initialisation: stream %u, " \
			"status %u", (unsigned)t, (unsigned)s);              \
	}                                                                    \
	cdm::FileIO *CreateFileIO(cdm::FileIOClient *client) override {     \
		void *p = malloc(sizeof(File));                              \
		return p ? new (p) File(core_, client) : NULL;               \
	}                                                                    \
	void RequestStorageId(uint32_t version) override {                  \
		cdm_log("cdm: the module asked for a storage ID (version %u); " \
			"there is none", (unsigned)version);                 \
		post(core_, [](void *p) {                                    \
			Core *cc = (Core *)p;                                \
			if (cc->cdm) cc->cdm->OnStorageId(0, NULL, 0);       \
		}, core_);                                                   \
	}

class Host10 : public cdm::Host_10 {
public:
	explicit Host10(Core *c) : core_(c) {}
	HOST_METHODS
private:
	Core *core_;
};

class Host11 : public cdm::Host_11 {
public:
	explicit Host11(Core *c) : core_(c) {}
	HOST_METHODS
	void ReportMetrics(cdm::MetricName name, uint64_t value) override {
		cdm_log("cdm: the module reported metric %u: %u",
			(unsigned)name, (unsigned)value);
	}
private:
	Core *core_;
};

Host10 *host10;
Host11 *host11;

void *get_host(int version, void *user)
{
	Core *c = (Core *)user;

	cdm_log("cdm: the module asked for host interface %d", version);
	if (version == 11) {
		if (host11 == NULL) {
			void *p = malloc(sizeof(Host11));
			host11 = p ? new (p) Host11(c) : NULL;
		}
		return static_cast<cdm::Host_11 *>(host11);
	}
	if (version == 10) {
		if (host10 == NULL) {
			void *p = malloc(sizeof(Host10));
			host10 = p ? new (p) Host10(c) : NULL;
		}
		return static_cast<cdm::Host_10 *>(host10);
	}
	return NULL;
}

/*
 * The test, a step at a time: each step asks the module one thing and
 * the host's answer posts the next.
 */
enum { S_CREATE, S_REQUEST, S_UPDATE, S_DECRYPT, S_END };
int step = S_CREATE;

void finish(Core *c, bool ok)
{
	c->passed = ok && c->failures == 0;
	__atomic_store_n(&c->done, true, __ATOMIC_RELEASE);
}

void next_step(Core *c)
{
	switch (step) {
	case S_CREATE:
		if (!c->initialised) {
			cdm_log("cdm: the test stops: the module refused to "
				"initialise");
			finish(c, false);
			return;
		}
		step = S_REQUEST;
		cdm_log("cdm: asking for a licence request for %u bytes of "
			"cenc init data", (unsigned int)c->test.init_len);
		c->cdm->CreateSessionAndGenerateRequest(2, cdm::kTemporary,
			cdm::kCenc, c->test.init_data,
			(uint32_t)c->test.init_len);
		return;
	case S_REQUEST:
		if (!c->message_seen)
			return;
		if (c->test.licence == NULL) {
			cdm_log("cdm: the test is over: the module made a "
				"session and its request; nothing was sent "
				"anywhere");
			step = S_END;
			finish(c, true);
			return;
		}
		step = S_UPDATE;
		c->cdm->UpdateSession(3, c->session, (uint32_t)strlen(c->session),
				      c->test.licence,
				      (uint32_t)c->test.licence_len);
		return;
	case S_UPDATE: {
		cdm::InputBuffer_2 in;
		cdm::SubsampleEntry sub;
		void *p;
		Block *out;
		cdm::Status st;

		if (!c->update_answered)
			return;
		step = S_DECRYPT;
		memset(&in, 0, sizeof(in));
		sub.clear_bytes = 0;
		sub.cipher_bytes = (uint32_t)c->test.sample_len;
		in.data = c->test.sample;
		in.data_size = (uint32_t)c->test.sample_len;
		in.encryption_scheme = cdm::EncryptionScheme::kCenc;
		in.key_id = c->test.key_id;
		in.key_id_size = 16;
		in.iv = c->test.iv;
		in.iv_size = 16;
		in.subsamples = &sub;
		in.num_subsamples = 1;
		in.timestamp = 40000;
		p = malloc(sizeof(Block));
		out = p ? new (p) Block() : NULL;
		if (out == NULL) {
			finish(c, false);
			return;
		}
		st = c->cdm->Decrypt(in, out);
		if (st != cdm::kSuccess || out->DecryptedBuffer() == NULL) {
			cdm_log("cdm: Decrypt gave status %u", (unsigned)st);
			finish(c, false);
		} else {
			cdm::Buffer *b = out->DecryptedBuffer();
			bool same = b->Size() == c->test.sample_len &&
				memcmp(b->Data(), c->test.expect,
				       c->test.sample_len) == 0;

			cdm_log("cdm: Decrypt gave %u bytes at %d us, %s",
				(unsigned)b->Size(), (int)out->Timestamp(),
				same ? "as expected" : "not as expected");
			finish(c, same && c->keys_seen);
		}
		out->~Block();
		free(out);
		step = S_END;
		return;
	}
	default:
		return;
	}
}

void *thread_main(void *arg)
{
	Core *c = (Core *)arg;
	void *inst = NULL;
	int64_t until;
	int v;

#if defined(__arm__)
	elf_thread_enter();
#endif
	cdm_log("cdm: the module test begins: %s", c->test.module);
	if (!module_open(&c->module, c->test.module)) {
		finish(c, false);
		return NULL;
	}
	if (c->module.init) {
		cdm_log("cdm: calling InitializeCdmModule_4");
		cdm_log_settle(3000);
		c->module.init();
		cdm_log("cdm: InitializeCdmModule_4 returned");
	}
	if (c->module.version)
		cdm_log("cdm: the module says it is version %s",
			c->module.version());
	for (v = 11; v >= 10 && inst == NULL; v--) {
		cdm_log("cdm: asking for interface %d", v);
		cdm_log_settle(3000);
		inst = c->module.create(v, c->test.key_system,
					(uint32_t)strlen(c->test.key_system),
					get_host, c);
		cdm_log("cdm: interface %d for %s: %s", v, c->test.key_system,
			inst ? "made" : "not made");
		if (inst != NULL)
			c->version = v;
	}
	if (inst == NULL) {
		cdm_log("cdm: the test stops: the module made no instance");
		finish(c, false);
		return NULL;
	}
	/* interfaces 10 and 11 are the same in every virtual function the
	 * host calls, in the same order */
	c->cdm = (cdm::ContentDecryptionModule_11 *)inst;
	/* no distinctive identifier; its own files kept, as a browser
	 * keeps a CDM's for it */
	cdm_log("cdm: initialising the instance");
	cdm_log_settle(3000);
	c->cdm->Initialize(false, true, false);
	until = now_ms() + 30000;
	while (!c->done && now_ms() < until)
		run_until(c, now_ms() + 100);
	if (!c->done) {
		cdm_log("cdm: the test stops: the module had not answered "
			"after 30 s (step %d)", step);
		finish(c, false);
	}
	/* let it finish what it started, then let it go */
	run_until(c, now_ms() + 200);
	c->cdm->Destroy();
	c->cdm = NULL;
	if (c->module.deinit)
		c->module.deinit();
	cdm_log("cdm: the module test is over: %s; %u calls were refused",
		c->passed ? "every step answered" : "it did not get through",
#if defined(__arm__)
		glibc_shim_refusals()
#else
		0u
#endif
		);
	return NULL;
}

} /* namespace */

extern "C" bool vita_cdm_test_start(const struct vita_cdm_test *t)
{
	Core *c;
	pthread_attr_t at;
	int r;

	if (core_now != NULL)
		return false;
	c = (Core *)calloc(1, sizeof(Core));
	if (c == NULL)
		return false;
	c->test = *t;
	pthread_mutex_init(&c->lock, NULL);
	pthread_cond_init(&c->cond, NULL);
#ifdef __vita__
	mkdir(t->store, 0777);
#else
	mkdir(t->store, 0700);
#endif
	pthread_attr_init(&at);
	/* the module's own code runs on this stack: a browser's is 8 MB, and
	 * 2 MB is what this system spares */
	pthread_attr_setstacksize(&at, 2u << 20);
	r = pthread_create(&c->thread, &at, thread_main, c);
	pthread_attr_destroy(&at);
	if (r != 0) {
		free(c);
		return false;
	}
	pthread_detach(c->thread);
	core_now = c;
	return true;
}

extern "C" bool vita_cdm_test_done(bool *passed)
{
	if (core_now == NULL)
		return false;
	if (!__atomic_load_n(&core_now->done, __ATOMIC_ACQUIRE))
		return false;
	if (passed)
		*passed = core_now->passed;
	return true;
}

extern "C" size_t vita_cdm_widevine_pssh(const uint8_t key_id[16],
					 uint8_t *out, size_t cap)
{
	/* a pssh box, version 0, of Widevine's system, whose data is its
	 * protocol buffer with the one key ID (field 2) */
	static const uint8_t system[16] = {
		0xed, 0xef, 0x8b, 0xa9, 0x79, 0xd6, 0x4a, 0xce,
		0xa3, 0xc8, 0x27, 0xdc, 0xd5, 0x1d, 0x21, 0xed };
	size_t n = 32 + 18;

	if (cap < n)
		return 0;
	out[0] = 0; out[1] = 0; out[2] = 0; out[3] = (uint8_t)n;
	memcpy(out + 4, "pssh", 4);
	memset(out + 8, 0, 4);
	memcpy(out + 12, system, 16);
	out[28] = 0; out[29] = 0; out[30] = 0; out[31] = 18;
	out[32] = 0x12;
	out[33] = 16;
	memcpy(out + 34, key_id, 16);
	return n;
}
