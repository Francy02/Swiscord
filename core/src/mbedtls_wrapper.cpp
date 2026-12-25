#include <mbedtls/error.h>
#include <sys/socket.h>
#include <unistd.h>

#include <common/logger.hpp>
#include <cstring>
#include <swiscord/mbedtls_wrapper.hpp>
#include <swiscord/tls_roots.hpp>

namespace {
// Parsed once and shared by every connection: read-only after construction.
struct TrustedRoots {
  mbedtls_x509_crt chain;
  int error;

  TrustedRoots() {
    mbedtls_x509_crt_init(&chain);
    // A positive result means that some roots could not be parsed.
    error = mbedtls_x509_crt_parse(
        &chain, reinterpret_cast<const unsigned char *>(SwiscordTls::roots_pem),
        sizeof(SwiscordTls::roots_pem));
  }
};

TrustedRoots &trusted_roots() {
  static TrustedRoots roots;
  return roots;
}
}  // namespace

std::string get_mbedtls_error(const char *, int err) {
  char buf[128];
  mbedtls_strerror(err, buf, sizeof(buf));
  return buf;
}

MBedTLSWrapper::MBedTLSWrapper(const std::string &hostname) {
  mbedtls_entropy_init(&_entropy);
  mbedtls_ctr_drbg_init(&_ctr_drbg);
  mbedtls_net_init(&_net);
  mbedtls_ssl_init(&_ssl);
  mbedtls_ssl_config_init(&_ssl_conf);

  int ret;
  if ((ret = mbedtls_ctr_drbg_seed(&_ctr_drbg, mbedtls_entropy_func, &_entropy,
                                   nullptr, 0)) != 0) {
    _error = get_mbedtls_error("mbedtls_ctr_drbg_seed", ret);
    return;
  }

  if ((ret = mbedtls_ssl_config_defaults(&_ssl_conf, MBEDTLS_SSL_IS_CLIENT,
                                         MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT)) != 0) {
    _error = get_mbedtls_error("mbedtls_ssl_config_defaults", ret);
    return;
  }

  TrustedRoots &roots = trusted_roots();
  if (roots.error != 0) {
    _error = "Cannot load trusted TLS roots (" + std::to_string(roots.error) + ")";
    return;
  }
  mbedtls_ssl_conf_ca_chain(&_ssl_conf, &roots.chain, nullptr);
  mbedtls_ssl_conf_rng(&_ssl_conf, mbedtls_ctr_drbg_random, &_ctr_drbg);
  mbedtls_ssl_conf_authmode(&_ssl_conf, MBEDTLS_SSL_VERIFY_REQUIRED);

  if ((ret = mbedtls_ssl_setup(&_ssl, &_ssl_conf)) != 0) {
    _error = get_mbedtls_error("mbedtls_ssl_setup", ret);
    return;
  }

  // Also enables the host name check: never continue without it.
  if ((ret = mbedtls_ssl_set_hostname(&_ssl, hostname.c_str())) != 0) {
    _error = get_mbedtls_error("mbedtls_ssl_set_hostname", ret);
    return;
  }
}

MBedTLSWrapper::~MBedTLSWrapper() {
  if (_net.fd >= 0) {
    Logger::write("Closing connection to %d\n", _net.fd);
    shutdown(_net.fd, SHUT_WR);
    close(_net.fd);
  }

  mbedtls_entropy_free(&_entropy);
  mbedtls_ctr_drbg_free(&_ctr_drbg);
  mbedtls_ssl_free(&_ssl);
  mbedtls_ssl_config_free(&_ssl_conf);
}

void MBedTLSWrapper::setFd(int fd) {
  _net.fd = fd;
  mbedtls_ssl_set_bio(&_ssl, &_net, mbedtls_net_send, mbedtls_net_recv,
                      nullptr);
}

bool MBedTLSWrapper::startSSL() {
  int ret;
  while ((ret = mbedtls_ssl_handshake(&_ssl)) != 0) {
    if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
        ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
      _error = get_mbedtls_error("mbedtls_ssl_handshake", ret);
      const uint32_t flags = mbedtls_ssl_get_verify_result(&_ssl);
      if (ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && flags != 0xFFFFFFFF) {
        if (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) {
          _error = "Certificate date not valid: check the console clock";
        } else if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
          _error = "Certificate does not match the server name";
        } else {
          _error = "Server certificate is not trusted";
        }
      }
      Logger::write("TLS handshake failed: -0x%x, verify flags 0x%x: %s\n",
                    static_cast<unsigned>(-ret), static_cast<unsigned>(flags),
                    _error.c_str());
      return false;
    }
  }
  return true;
}

int MBedTLSWrapper::write(const unsigned char *data, size_t data_size) {
  return mbedtls_ssl_write(&_ssl, data, data_size);
}

int MBedTLSWrapper::read(unsigned char *buf, size_t buf_size) {
  if (_leftover_offset < _leftover_buf.size()) {
    size_t avail = _leftover_buf.size() - _leftover_offset;
    size_t to_copy = avail < buf_size ? avail : buf_size;
    std::memcpy(buf, _leftover_buf.data() + _leftover_offset, to_copy);
    _leftover_offset += to_copy;
    if (_leftover_offset >= _leftover_buf.size()) {
      _leftover_buf.clear();
      _leftover_offset = 0;
    }
    return static_cast<int>(to_copy);
  }
  return mbedtls_ssl_read(&_ssl, buf, buf_size);
}

void MBedTLSWrapper::unread(const unsigned char *data, size_t data_size) {
  if (data_size == 0) {
    return;
  }
  if (_leftover_offset >= _leftover_buf.size()) {
    _leftover_buf.assign(reinterpret_cast<const char *>(data), data_size);
    _leftover_offset = 0;
  } else {
    _leftover_buf.erase(0, _leftover_offset);
    _leftover_offset = 0;
    _leftover_buf.append(reinterpret_cast<const char *>(data), data_size);
  }
}

bool MBedTLSWrapper::hasPendingData() const {
  return (_leftover_offset < _leftover_buf.size()) ||
         (mbedtls_ssl_get_bytes_avail(&_ssl) > 0);
}
