/* 自签测试证书（CN=localhost，SAN 里有 127.0.0.1），到 2126 年过期。
 * 生成命令见 test/fixtures/tls/README.md。tls_test.c 和 net_test.c 共用这一份。 */
#ifndef ST_TLS_FIXTURE_PEM_H
#define ST_TLS_FIXTURE_PEM_H

static const char kServerCertPem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDAzCCAeugAwIBAgIUNXqyvsClnG/Ntby8WgXygRpBBXcwDQYJKoZIhvcNAQEL\n"
    "BQAwFDESMBAGA1UEAwwJbG9jYWxob3N0MCAXDTI2MTIwNzA0MTM1NVoYDzIxMjYx\n"
    "MTEzMDQxMzU1WjAUMRIwEAYDVQQDDAlsb2NhbGhvc3QwggEiMA0GCSqGSIb3DQEB\n"
    "AQUAA4IBDwAwggEKAoIBAQCyc7lb7FGnbT9tGUPqq9O4nQBnXnh+NTVRhnMfICLi\n"
    "ze5/9fN5L96YBlbIA3q7ixGOG+/ryycyHoK3UbuObyl4U7WH9ZQ/0WaNM01pRQfD\n"
    "n4pPc/ukgQfvfAzK4Iq84/0QZkahNbnXCaaIN6nHHLTDg2sIxy+44ZzkiwquHg63\n"
    "mPAbXQUzIhwrYvedWk7RM2wU0JbOcZLUbiYGQElucQv+SZCQ0d3yrDOAiNROu7CI\n"
    "qpI43kpVOsAy+DwghPrcbmDSh5IDmaNcYJvP0IxzMchj9wfRI1gzioc5OPnuCBEP\n"
    "E0L8DpIIfCvYbWNRmJwZIVFVaoT74eKG0s2an/1c5o+nAgMBAAGjSzBJMBoGA1Ud\n"
    "EQQTMBGCCWxvY2FsaG9zdIcEfwAAATAMBgNVHRMEBTADAQH/MB0GA1UdDgQWBBTW\n"
    "PShz+UFRAeLAE+/U8jl2SFXwATANBgkqhkiG9w0BAQsFAAOCAQEAIbxabs7+ViBR\n"
    "PvKCvYXQtNJOcRIMhg920downMDgmTPktDg8LYfEaUaDhvhxFPCfjPYmz2gi8W6Z\n"
    "Ij9udUAtOArdyTFfnv79uc9lPmw6/rhDZ/l0+ve1kH4JdTam62oT5C6DJ94aGhsH\n"
    "cGwNb3uSvP4Oyf/QewQ0ZZ0pBsuk1kFPVho3tDBoqoNbjHeSnbu40/RQ/Up8gHP0\n"
    "RY3f4geUVEulzMSfiTr9EH6FP+hG9BRAMH107TsmzB6qxoPxjsM+gpM6SV3RiYXH\n"
    "pDlNQDMffVre4HWPnVL/DvyJtGRUNtGdA9Nwd+YkaOn6bqzCs4ZbvZVcfr1EzWV6\n"
    "oZ8TCYd94A==\n"
    "-----END CERTIFICATE-----\n"
    "";

static const char kServerKeyPem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvAIBADANBgkqhkiG9w0BAQEFAASCBKYwggSiAgEAAoIBAQCyc7lb7FGnbT9t\n"
    "GUPqq9O4nQBnXnh+NTVRhnMfICLize5/9fN5L96YBlbIA3q7ixGOG+/ryycyHoK3\n"
    "UbuObyl4U7WH9ZQ/0WaNM01pRQfDn4pPc/ukgQfvfAzK4Iq84/0QZkahNbnXCaaI\n"
    "N6nHHLTDg2sIxy+44ZzkiwquHg63mPAbXQUzIhwrYvedWk7RM2wU0JbOcZLUbiYG\n"
    "QElucQv+SZCQ0d3yrDOAiNROu7CIqpI43kpVOsAy+DwghPrcbmDSh5IDmaNcYJvP\n"
    "0IxzMchj9wfRI1gzioc5OPnuCBEPE0L8DpIIfCvYbWNRmJwZIVFVaoT74eKG0s2a\n"
    "n/1c5o+nAgMBAAECggEABDZ62JfedkiRd+wMmunTNeda9EBvhsc5ytgU4qtkYhyr\n"
    "deY4CRM0uuZiE8G6mtqAdRg6v0MiBJW3efLE2JV451LOlSGajjEi2HrZZ9P4iB6S\n"
    "6ieaTWVlwGUaJjX2gIQUsYJAm5tZl6EuMca39tqPd+gj1ZFiPTKc/MDoOnkSLt+0\n"
    "D6dII9zjV3ZUQf8JeMfm7Ud7IqRiaN3H45mWYlsfnTBaOs5hL5ksNuXAe2CiOyGc\n"
    "y6hwX85n3TRRoX1WcyOHdVeahHCgQ6Tlgx2P5Iy6/akqQJsGAtR1D/5PnB2aszJe\n"
    "Jl8FCi1Osap8B4dDFQ0rbwCZ54O2SCQSq5C6VQka8QKBgQD259ELWFH6bc19ewo7\n"
    "A7ry9/oPEzJjOygNNdZDaFlLZaRM1tGW0K/DN6vLYn/xNWHE3LqSbsQ6M9xgt9oU\n"
    "qfUQy47TZPZGHcKJGggShFWwWZlWGKeqNtaxFhvbEteusPIXzFFFC+eywUjKSQC4\n"
    "kDhJUhfwlYmqZ963xIrqULpx0QKBgQC5Bm3CA62LKm5H6sdMnUlPIzk+U/BjmHhb\n"
    "DAM3z2fejHZCPRzulfHFBJ19OO8sw2l3PxbjvDIhkcMc78YgxnUFpR3/R/6AQCmr\n"
    "yiaDdM9Ro87NlYZOIAjDx2KSFhYUFMNEDJsCYpYJ5zYv9kLnpajHV+V4xpkBIOhs\n"
    "fSKFgT+P9wKBgHOxmlW7k+ZJz1Et91RB4jb5lZW8xA6VaKYQBQ9e9QCMZxmOS3Vk\n"
    "4gcSrhBGXnczMVXirBXzi0VOicRUQf8OyIOPLqTFmVSvmzlNFl0+3zwcL+qU8POk\n"
    "cKNYHcNgp+n2heo61hYJhw9O3IHVBV52TbmlmwwjtfdAZq8rjIBRRZwRAoGAFTgj\n"
    "hkidsoQfOag3SxYOvkCv4/IEc6ecxfROuivTIbbCKT6Q/tu7anjpBt9srpmKkt5t\n"
    "ZZjDtw3cbokhE8kuyoLxOcGr8lFpdgYs/I586EP9B57KVFNgLfPD3jUiOxNWgYtg\n"
    "i5l604/sqvt3GNHq1VHDQ2KjUXnQrgB74Qu9mmkCgYAJAuz8oNkPmBhZR4djFVgY\n"
    "gseIWYgYmstZg355/PeZCzubGSngCsn10pLNdBwaRi+xeVDSDwM3uTzOO7v36j5Y\n"
    "HTW3tyZV8DeE/4WSnd7LI/eDjAJMvqLGr+4SktFcOxhxg7M8Wa6eeNOD5hYKfGNz\n"
    "zAP7Jzs3865IzwMqW2l8mQ==\n"
    "-----END PRIVATE KEY-----\n"
    "";



#endif
