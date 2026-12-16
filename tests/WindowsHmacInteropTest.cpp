#include "jwt-cpp/jwt.h"
#include <bcrypt.h>
#include <gtest/gtest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
	struct BcryptAlgorithm {
		BCRYPT_ALG_HANDLE handle = nullptr;

		~BcryptAlgorithm() {
			if (handle != nullptr) BCryptCloseAlgorithmProvider(handle, 0);
		}
	};

	struct BcryptHash {
		BCRYPT_HASH_HANDLE handle = nullptr;

		~BcryptHash() {
			if (handle != nullptr) BCryptDestroyHash(handle);
		}
	};

	void check_bcrypt(NTSTATUS status, const char* operation) {
		if (!BCRYPT_SUCCESS(status)) throw std::runtime_error(std::string(operation) + " failed");
	}

	std::string base64url(const std::string& value) {
		return jwt::base::trim<jwt::alphabet::base64url>(jwt::base::encode<jwt::alphabet::base64url>(value));
	}

	std::string bcrypt_hmac_sha256(const std::string& key, const std::string& data) {
		BcryptAlgorithm algorithm;
		check_bcrypt(BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr,
			BCRYPT_ALG_HANDLE_HMAC_FLAG), "BCryptOpenAlgorithmProvider");

		DWORD object_size = 0;
		DWORD result_size = 0;
		check_bcrypt(BCryptGetProperty(algorithm.handle, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size),
			sizeof(object_size), &result_size, 0), "BCryptGetProperty");
		if (result_size != sizeof(object_size)) throw std::runtime_error("BCryptGetProperty returned an invalid size");

		std::vector<BYTE> object(object_size);
		BcryptHash hash;
		check_bcrypt(BCryptCreateHash(algorithm.handle, &hash.handle, object.data(), object_size,
			reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())), static_cast<ULONG>(key.size()), 0),
			"BCryptCreateHash");
		check_bcrypt(BCryptHashData(hash.handle, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
			static_cast<ULONG>(data.size()), 0), "BCryptHashData");

		std::string digest(32, '\0');
		check_bcrypt(BCryptFinishHash(hash.handle, reinterpret_cast<PUCHAR>(&digest[0]),
			static_cast<ULONG>(digest.size()), 0), "BCryptFinishHash");
		return digest;
	}
} // namespace

TEST(WindowsHmacInteropTest, Hs256MatchesBcryptAndRejectsTamperedSignature) {
	const std::string key = "integration-test-key-not-a-secret";
	const std::string unsigned_token = base64url("{\"alg\":\"HS256\",\"typ\":\"JWT\"}") + "." +
		base64url("{\"sub\":\"integration-test\",\"role\":\"admin\"}");
	const auto expected_signature = bcrypt_hmac_sha256(key, unsigned_token);
	std::error_code error;
	const auto actual_signature = jwt::algorithm::hs256(key).sign(unsigned_token, error);
	ASSERT_FALSE(error) << error.message();
	EXPECT_EQ(expected_signature, actual_signature);

	auto token = jwt::decode(unsigned_token + "." + base64url(expected_signature));
	jwt::verify().allow_algorithm(jwt::algorithm::hs256(key)).verify(token, error);
	ASSERT_FALSE(error) << error.message();

	auto tampered_signature = expected_signature;
	tampered_signature[0] ^= 1;
	auto tampered_token = jwt::decode(unsigned_token + "." + base64url(tampered_signature));
	jwt::verify().allow_algorithm(jwt::algorithm::hs256(key)).verify(tampered_token, error);
	EXPECT_EQ(std::error_code(jwt::error::signature_verification_error::invalid_signature), error);
}

TEST(WindowsRsaTest, RejectsMissingKey) {
	try {
		jwt::crypto::algorithm::rs256 algorithm("");
		FAIL() << "Expected an exception for a missing RSA key";
	} catch (const jwt::error::rsa_exception& error) {
		EXPECT_EQ(std::error_code(jwt::error::rsa_error::no_key_provided), error.code());
	}
}
