/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A stand-in for the module a user puts at cdm/libwidevinecdm.so, for
 * testing VitaSurf's Encrypted Media Extensions host (vita/cdm/cdm_eme.cpp)
 * on the build machine: it answers to Widevine's key system name and has
 * interface 10 alone, as Widevine 4.10.2662.3 does, and knows nothing of
 * Widevine's own protocol. Its licence is
 *
 *	key ID (16 bytes), key (16 bytes), what to do next (0 or 1 byte)
 *
 * where 'r' has it ask for a renewal, tell of an expiry and let the key
 * expire 100 ms later, and 'c' has it close the session then. It resolves an update
 * before it tells of the keys, as Widevine does. The media keys are
 * ISO/IEC 23001-7's cenc, AES-128-CTR.
 *
 * It says on standard error what a test cannot see otherwise: how many
 * instances there are, and calls that break the interface's rules.
 */

#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>

#include "content_decryption_module.h"

namespace {

int live;

class Cdm : public cdm::ContentDecryptionModule_10,
	    public cdm::FileIOClient {
public:
	Cdm(cdm::Host_10 *host) : host_(host), file_(nullptr),
		sessions_(0), have_key_(false), next_(0), decoding_(false)
	{
		fprintf(stderr, "eme-cdm: made, %d live\n",
			__atomic_add_fetch(&live, 1, __ATOMIC_SEQ_CST));
	}

	void Initialize(bool, bool persistent, bool) override
	{
		fprintf(stderr, "eme-cdm: persistent state %s\n",
			persistent ? "allowed" : "not allowed");
		host_->SetTimer(30, nullptr);
	}

	void TimerExpired(void *context) override
	{
		if (context == nullptr) {
			host_->OnInitialized(true);
			return;
		}
		if (next_ == 'c') {
			host_->OnSessionClosed(sid_, strlen(sid_));
		} else {
			host_->OnSessionMessage(sid_, strlen(sid_),
				cdm::kLicenseRenewal, "renew", 5);
			host_->OnExpirationChange(sid_, strlen(sid_),
						  2000000000.0);
			have_key_ = false;
			keys(cdm::kExpired);
		}
	}

	void GetStatusForPolicy(uint32_t id, const cdm::Policy &p) override
	{
		host_->OnResolveKeyStatusPromise(id,
			p.min_hdcp_version == cdm::kHdcpVersionNone ?
			cdm::kUsable : cdm::kOutputRestricted);
	}

	void SetServerCertificate(uint32_t id, const uint8_t *d,
				  uint32_t n) override
	{
		if (n > 0 && d[0] == 1)
			host_->OnResolvePromise(id);
		else
			host_->OnRejectPromise(id, cdm::kExceptionTypeError, 7,
					       "bad certificate", 15);
	}

	void CreateSessionAndGenerateRequest(uint32_t id, cdm::SessionType,
		cdm::InitDataType, const uint8_t *d, uint32_t n) override
	{
		snprintf(sid_, sizeof(sid_), "session-%d", ++sessions_);
		host_->OnResolveNewSessionPromise(id, sid_, strlen(sid_));
		host_->OnSessionMessage(sid_, strlen(sid_),
			cdm::kLicenseRequest, (const char *)d, n);
	}

	void LoadSession(uint32_t id, cdm::SessionType, const char *sid,
			 uint32_t n) override
	{
		if (n != 5 || memcmp(sid, "saved", 5) != 0) {
			host_->OnResolveNewSessionPromise(id, nullptr, 0);
			return;
		}
		strcpy(sid_, "saved");
		memset(kid_, 0x55, sizeof(kid_));
		host_->OnResolveNewSessionPromise(id, sid_, n);
		keys(cdm::kUsable);
	}

	void UpdateSession(uint32_t id, const char *, uint32_t,
			   const uint8_t *d, uint32_t n) override
	{
		if (n != 32 && n != 33) {
			host_->OnRejectPromise(id, cdm::kExceptionTypeError, 9,
					       "bad licence", 11);
			return;
		}
		memcpy(kid_, d, 16);
		memcpy(key_, d + 16, 16);
		have_key_ = true;
		next_ = n == 33 ? d[32] : 0;
		host_->OnResolvePromise(id);
		keys(cdm::kUsable);
		if (next_ != 0)
			host_->SetTimer(100, this);
	}

	void CloseSession(uint32_t id, const char *sid, uint32_t n) override
	{
		have_key_ = false;
		host_->OnSessionClosed(sid, n);
		host_->OnResolvePromise(id);
	}

	void RemoveSession(uint32_t id, const char *sid, uint32_t n) override
	{
		have_key_ = false;
		keys(cdm::kReleased);
		host_->OnSessionMessage(sid, n, cdm::kLicenseRelease,
					"release", 7);
		host_->OnResolvePromise(id);
	}

	cdm::Status Decrypt(const cdm::InputBuffer_2 &in,
			    cdm::DecryptedBlock *out) override
	{
		cdm::Buffer *b;

		if (!have_key_ || in.key_id_size != 16 ||
		    memcmp(in.key_id, kid_, 16) != 0)
			return cdm::kNoKey;
		b = host_->Allocate(in.data_size);
		if (b == nullptr || !ctr(in, b->Data()))
			return cdm::kDecryptError;
		b->SetSize(in.data_size);
		out->SetDecryptedBuffer(b);
		out->SetTimestamp(in.timestamp);
		return cdm::kSuccess;
	}

	cdm::Status InitializeAudioDecoder(const cdm::AudioDecoderConfig_2 &)
		override { return cdm::kInitializationError; }

	cdm::Status InitializeVideoDecoder(const cdm::VideoDecoderConfig_2 &c)
		override
	{
		size_ = c.coded_size;
		decoding_ = true;
		return cdm::kSuccess;
	}

	void DeinitializeDecoder(cdm::StreamType) override
	{
		decoding_ = false;
	}

	void ResetDecoder(cdm::StreamType) override {}

	/* a grey picture for each sample it is right to be given */
	cdm::Status DecryptAndDecodeFrame(const cdm::InputBuffer_2 &in,
					  cdm::VideoFrame *f) override
	{
		uint32_t y = size_.width * size_.height, n = y + y / 2;
		cdm::Buffer *b;

		if (!decoding_)
			return cdm::kDecodeError;
		if (in.data == nullptr)
			return cdm::kNeedMoreData;
		if (in.encryption_scheme == cdm::EncryptionScheme::kUnencrypted) {
			if (in.key_id != nullptr || in.key_id_size != 0 ||
			    in.iv_size != 0 || in.num_subsamples != 0) {
				fprintf(stderr, "eme-cdm: BAD: a clear sample "
					"with a key\n");
				return cdm::kDecodeError;
			}
		} else if (in.iv_size == 0) {
			fprintf(stderr, "eme-cdm: BAD: an encrypted sample "
				"with no IV\n");
			return cdm::kDecryptError;
		} else if (!have_key_) {
			return cdm::kNoKey;
		}
		b = host_->Allocate(n);
		if (b == nullptr)
			return cdm::kDecodeError;
		memset(b->Data(), 128, n);
		b->SetSize(n);
		f->SetFormat(cdm::kI420);
		f->SetSize(size_);
		f->SetFrameBuffer(b);
		f->SetPlaneOffset(cdm::kYPlane, 0);
		f->SetPlaneOffset(cdm::kUPlane, y);
		f->SetPlaneOffset(cdm::kVPlane, y + y / 4);
		f->SetStride(cdm::kYPlane, size_.width);
		f->SetStride(cdm::kUPlane, size_.width / 2);
		f->SetStride(cdm::kVPlane, size_.width / 2);
		f->SetTimestamp(in.timestamp);
		return cdm::kSuccess;
	}

	cdm::Status DecryptAndDecodeSamples(const cdm::InputBuffer_2 &,
		cdm::AudioFrames *) override { return cdm::kDecodeError; }
	void OnPlatformChallengeResponse(
		const cdm::PlatformChallengeResponse &) override {}
	void OnQueryOutputProtectionStatus(cdm::QueryResult, uint32_t,
					   uint32_t) override {}
	void OnStorageId(uint32_t, const uint8_t *, uint32_t) override {}

	/* a file closed with its opening unanswered, and a timer still to
	   come, as an instance let go in the middle of things leaves them */
	void Destroy() override
	{
		file_ = host_->CreateFileIO(this);
		if (file_ != nullptr) {
			file_->Open("last", 4);
			file_->Close();
		}
		host_->SetTimer(50, this);
		fprintf(stderr, "eme-cdm: destroyed, %d live\n",
			__atomic_sub_fetch(&live, 1, __ATOMIC_SEQ_CST));
		this->~Cdm();
		free(this);
	}

	void OnOpenComplete(Status) override { late(); }
	void OnReadComplete(Status, const uint8_t *, uint32_t) override { late(); }
	void OnWriteComplete(Status) override { late(); }

private:
	void late()
	{
		fprintf(stderr, "eme-cdm: BAD: a closed file answered\n");
	}

	void keys(cdm::KeyStatus status)
	{
		cdm::KeyInformation k;

		k.key_id = kid_;
		k.key_id_size = 16;
		k.status = status;
		k.system_code = 0;
		host_->OnSessionKeysChange(sid_, strlen(sid_),
					   status == cdm::kUsable, &k, 1);
	}

	bool ctr(const cdm::InputBuffer_2 &in, uint8_t *out)
	{
		uint8_t iv[16] = { 0 };
		EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
		int n = 0;
		bool ok;

		memcpy(iv, in.iv, in.iv_size < 16 ? in.iv_size : 16);
		ok = c != nullptr &&
			EVP_DecryptInit_ex(c, EVP_aes_128_ctr(), nullptr, key_,
					   iv) == 1 &&
			EVP_DecryptUpdate(c, out, &n, in.data,
					  (int)in.data_size) == 1;
		EVP_CIPHER_CTX_free(c);
		return ok;
	}

	cdm::Host_10 *host_;
	cdm::FileIO *file_;
	int sessions_;
	bool have_key_;
	uint8_t next_;
	bool decoding_;
	char sid_[32];
	uint8_t kid_[16], key_[16];
	cdm::Size size_;
};

} // namespace

extern "C" {

CDM_API void InitializeCdmModule_4() {}
CDM_API void DeinitializeCdmModule() {}
CDM_API const char *GetCdmVersion() { return "eme-cdm"; }
CDM_API int EmeCdmLive() { return __atomic_load_n(&live, __ATOMIC_SEQ_CST); }

CDM_API void *CreateCdmInstance(int version, const char *key_system,
				uint32_t size, GetCdmHostFunc get_host,
				void *user)
{
	void *h, *p;

	if (version != 10 || size != 18 ||
	    memcmp(key_system, "com.widevine.alpha", size) != 0)
		return nullptr;
	h = get_host(10, user);
	p = h != nullptr ? malloc(sizeof(Cdm)) : nullptr;
	if (p == nullptr)
		return nullptr;
	return static_cast<cdm::ContentDecryptionModule_10 *>(
		new (p) Cdm(static_cast<cdm::Host_10 *>(h)));
}

}
