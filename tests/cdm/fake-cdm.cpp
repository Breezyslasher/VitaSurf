/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A stand-in content decryption module for testing VitaSurf's module
 * loader and host (vita/cdm), built as a real one is: a 32-bit ARM
 * shared object for Linux, against glibc, with C++. It uses what such a
 * module uses of its host and of glibc: the host's timer, files and
 * buffers; threads, a lock made by a static initialiser, a thread-local
 * variable, a guarded static, clocks, the random device, a refused
 * file, getauxval, snprintf.
 *
 * Its "licence" is the key, and its "decryption" XORs each byte with
 * the key and the IV, which is enough to see a sample go through.
 */

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <locale.h>
#include <langinfo.h>
#include <link.h>
#include <sstream>
#include <semaphore.h>
#include <setjmp.h>
#include <sys/auxv.h>
#include <time.h>
#include <unistd.h>
#include <new>
#include <stdlib.h>

/* a glibc function nothing stands in for, so the loader's stub for it
   is called and logs its name */
extern "C" int getloadavg(double *, int);
extern "C" void *__libc_malloc(size_t);
extern "C" void __libc_free(void *);

#include "content_decryption_module.h"

namespace {

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t rlock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
thread_local int calls_here = 0;
int worker_ran = 0;

/* zeroed data larger than a block a Vita application may run code from,
   as Widevine's 14 MB is, with a pointer to it its loader relocates */
unsigned char large[24u << 20];
unsigned char *large_at[2] = { large, large + sizeof(large) - 1 };

struct Seen {
	Seen() { snprintf(text, sizeof(text), "made %d", 42); }
	char text[16];
};

Seen &seen()
{
	static Seen s;	/* a guarded static */
	return s;
}

void *worker(void *arg)
{
	pthread_mutex_lock(&lock);
	worker_ran = *(int *)arg;
	pthread_mutex_unlock(&lock);
	return nullptr;
}

class Fake : public cdm::ContentDecryptionModule_11,
	     public cdm::FileIOClient {
public:
	explicit Fake(cdm::Host_11 *host) : host_(host), file_(nullptr),
		have_key_(false) {}

	void Initialize(bool, bool, bool) override
	{
		struct timespec ts;
		int fd, arg = 7;
		pthread_t t;
		unsigned char r[8];

		clock_gettime(CLOCK_MONOTONIC, &ts);
		fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
		if (fd < 0 || read(fd, r, sizeof(r)) != (int)sizeof(r))
			fail_ = "random";
		close(fd);
		if (open("/proc/self/status", O_RDONLY) >= 0)
			fail_ = "a file it should not have";
		/* /proc/self/maps lists this module's own code by its path,
		   as Linux does; /proc/net/unix is its header alone */
		{
			char m[16384];
			size_t got = 0;
			ssize_t k;

			fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
			while (fd >= 0 && got < sizeof(m) - 1 &&
			       (k = read(fd, m + got, 100)) > 0)
				got += (size_t)k;
			m[got] = 0;
			if (fd < 0 || close(fd) != 0 ||
			    strstr(m, "r-xp") == nullptr ||
			    strstr(m, "libfakecdm.so\n") == nullptr)
				fail_ = "its maps";
			fd = open("/proc/net/unix", O_RDONLY);
			got = fd < 0 ? 0 : (size_t)read(fd, m, sizeof(m) - 1);
			m[got] = 0;
			if (fd < 0 || strncmp(m, "Num       RefCount", 18) != 0)
				fail_ = "its sockets";
			close(fd);
		}
		if (!(getauxval(AT_HWCAP) & 4096))
			fail_ = "no NEON";
		pthread_mutex_lock(&rlock);
		pthread_mutex_lock(&rlock);
		pthread_mutex_unlock(&rlock);
		pthread_mutex_unlock(&rlock);
		if (pthread_create(&t, nullptr, worker, &arg) != 0 ||
		    pthread_join(t, nullptr) != 0 || worker_ran != 7)
			fail_ = "a thread";
		calls_here++;
		if (strcmp(seen().text, "made 42") != 0)
			fail_ = "a static";
		/* libstdc++'s locale machinery, as a module's static
		   libstdc++ starts it: the C locale through newlocale, its
		   ctype tables read from the locale itself */
		{
			std::ostringstream os;
			std::wostringstream ws;
			locale_t c = newlocale(LC_ALL_MASK, "C", (locale_t)0);

			os << 42 << ' ' << 1.5;
			ws << L"w" << 7;
			if (os.str() != "42 1.5" || ws.str() != L"w7")
				fail_ = "a string stream";
			if (c == (locale_t)0 || c->__ctype_b == nullptr ||
			    !(c->__ctype_b['a'] & _ISalpha) ||
			    strcmp(nl_langinfo_l(RADIXCHAR, c), ".") != 0 ||
			    uselocale((locale_t)0) != LC_GLOBAL_LOCALE)
				fail_ = "the C locale";
			if (newlocale(LC_ALL_MASK, "fr_FR.UTF-8",
				      (locale_t)0) != (locale_t)0)
				fail_ = "a locale this system has not";
			if (c != (locale_t)0)
				freelocale(c);
		}
		/* glibc's allocator by its own names, semaphores, and a
		   jump back through setjmp, as Widevine imports them */
		{
			sem_t sem;
			jmp_buf jb;
			volatile int jumped = 0;
			void *p = __libc_malloc(64);

			if (p == nullptr)
				fail_ = "__libc_malloc";
			__libc_free(p);
			if (sem_init(&sem, 0, 1) != 0 || sem_trywait(&sem) != 0 ||
			    sem_trywait(&sem) == 0 || sem_post(&sem) != 0 ||
			    sem_wait(&sem) != 0 || sem_destroy(&sem) != 0)
				fail_ = "a semaphore";
			if (setjmp(jb) == 0) {
				jumped = 1;
				longjmp(jb, 5);
			}
			if (jumped != 1)
				fail_ = "setjmp";
		}
		/* struct dl_phdr_info as glibc lays it out, its counts and
		   the module's thread-local block among it */
		{
			auto one = [](struct dl_phdr_info *i, size_t n, void *d) {
				if (n == sizeof(*i) && i->dlpi_phnum > 0 &&
				    i->dlpi_adds == 1 && i->dlpi_subs == 0)
					++*(int *)d;
				return 0;
			};
			int seen_ok = 0;

			dl_iterate_phdr(one, &seen_ok);
			if (seen_ok != 1)
				fail_ = "dl_iterate_phdr";
		}
		if (large_at[0] != large || *large_at[0] != 0 ||
		    *large_at[1] != 0 || large[sizeof(large) / 2] != 0)
			fail_ = "zeroed data";
		large[sizeof(large) / 2] = 1;
		*large_at[1] = 2;
		if (large[sizeof(large) - 1] != 2)
			fail_ = "zeroed data written";
		double load[1];

		getloadavg(load, 1);
		host_->SetTimer(10, this);
	}

	void TimerExpired(void *) override
	{
		file_ = host_->CreateFileIO(this);
		file_->Open("state", 5);
	}

	void OnOpenComplete(Status s) override
	{
		if (s != Status::kSuccess) {
			done(false);
			return;
		}
		file_->Write((const uint8_t *)"vita", 4);
	}

	void OnWriteComplete(Status s) override
	{
		if (s != Status::kSuccess) {
			done(false);
			return;
		}
		file_->Read();
	}

	void OnReadComplete(Status s, const uint8_t *d, uint32_t n) override
	{
		bool ok = s == Status::kSuccess && n == 4 &&
			memcmp(d, "vita", 4) == 0;

		file_->Close();
		file_ = nullptr;
		done(ok);
	}

	void done(bool ok)
	{
		if (fail_ != nullptr) {
			fprintf(stderr, "fake: failed at %s\n", fail_);
			ok = false;
		} else {
			fprintf(stderr, "fake: thread-local calls %d\n", calls_here);
		}
		host_->OnInitialized(ok);
	}

	void GetStatusForPolicy(uint32_t id, const cdm::Policy &) override
	{
		host_->OnResolveKeyStatusPromise(id, cdm::kUsable);
	}

	void SetServerCertificate(uint32_t id, const uint8_t *, uint32_t) override
	{
		host_->OnResolvePromise(id);
	}

	void CreateSessionAndGenerateRequest(uint32_t id, cdm::SessionType,
					     cdm::InitDataType,
					     const uint8_t *data,
					     uint32_t size) override
	{
		host_->OnResolveNewSessionPromise(id, "fake-1", 6);
		host_->OnSessionMessage("fake-1", 6, cdm::kLicenseRequest,
					(const char *)data, size);
	}

	void LoadSession(uint32_t id, cdm::SessionType, const char *,
			 uint32_t) override
	{
		host_->OnRejectPromise(id, cdm::kExceptionNotSupportedError, 0,
				       "no", 2);
	}

	void UpdateSession(uint32_t id, const char *sid, uint32_t sn,
			   const uint8_t *licence, uint32_t n) override
	{
		cdm::KeyInformation k;
		static const uint8_t kid[16] = { 0 };

		if (n != 16) {
			host_->OnRejectPromise(id, cdm::kExceptionTypeError, 0,
					       "bad", 3);
			return;
		}
		memcpy(key_, licence, 16);
		have_key_ = true;
		k.key_id = kid;
		k.key_id_size = 16;
		k.status = cdm::kUsable;
		k.system_code = 0;
		host_->OnSessionKeysChange(sid, sn, true, &k, 1);
		host_->OnResolvePromise(id);
	}

	void CloseSession(uint32_t id, const char *sid, uint32_t sn) override
	{
		host_->OnSessionClosed(sid, sn);
		host_->OnResolvePromise(id);
	}

	void RemoveSession(uint32_t id, const char *, uint32_t) override
	{
		host_->OnResolvePromise(id);
	}

	cdm::Status Decrypt(const cdm::InputBuffer_2 &in,
			    cdm::DecryptedBlock *out) override
	{
		cdm::Buffer *b;
		uint32_t i;

		if (!have_key_)
			return cdm::kNoKey;
		b = host_->Allocate(in.data_size);
		if (b == nullptr)
			return cdm::kDecryptError;
		for (i = 0; i < in.data_size; i++)
			b->Data()[i] = in.data[i] ^ key_[i % 16] ^ in.iv[i % 16];
		b->SetSize(in.data_size);
		out->SetDecryptedBuffer(b);
		out->SetTimestamp(in.timestamp);
		return cdm::kSuccess;
	}

	cdm::Status InitializeAudioDecoder(const cdm::AudioDecoderConfig_2 &) override { return cdm::kInitializationError; }
	cdm::Status InitializeVideoDecoder(const cdm::VideoDecoderConfig_2 &) override { return cdm::kInitializationError; }
	void DeinitializeDecoder(cdm::StreamType) override {}
	void ResetDecoder(cdm::StreamType) override {}
	cdm::Status DecryptAndDecodeFrame(const cdm::InputBuffer_2 &, cdm::VideoFrame *) override { return cdm::kDecodeError; }
	cdm::Status DecryptAndDecodeSamples(const cdm::InputBuffer_2 &, cdm::AudioFrames *) override { return cdm::kDecodeError; }
	void OnPlatformChallengeResponse(const cdm::PlatformChallengeResponse &) override {}
	void OnQueryOutputProtectionStatus(cdm::QueryResult, uint32_t, uint32_t) override {}
	void OnStorageId(uint32_t, const uint8_t *, uint32_t) override {}
	void Destroy() override { this->~Fake(); free(this); }

private:
	cdm::Host_11 *host_;
	cdm::FileIO *file_;
	const char *fail_ = nullptr;
	uint8_t key_[16];
	bool have_key_;
};

} // namespace

extern "C" {

CDM_API void InitializeCdmModule_4() {}
CDM_API void DeinitializeCdmModule() {}
CDM_API const char *GetCdmVersion() { return "fake-1.0"; }

CDM_API void *CreateCdmInstance(int version, const char *key_system,
				uint32_t size, GetCdmHostFunc get_host,
				void *user)
{
	void *h, *p;

	if (version != 11 || size != strlen("org.vitasurf.fake") ||
	    memcmp(key_system, "org.vitasurf.fake", size) != 0)
		return nullptr;
	h = get_host(11, user);
	p = malloc(sizeof(Fake));
	if (h == nullptr || p == nullptr)
		return nullptr;
	return static_cast<cdm::ContentDecryptionModule_11 *>(
		new (p) Fake(static_cast<cdm::Host_11 *>(h)));
}

}
