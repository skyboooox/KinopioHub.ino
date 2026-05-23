#include "Esp32TlsUpgradeClient.h"

#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)

#include <esp_crt_bundle.h>
#include <lwip/sockets.h>
#include <errno.h>
#include <fcntl.h>

namespace {

bool fillError(KinopioErrorState& error, KinopioError code, int tlsCode, const char* fallbackMessage) {
  error.code = code;
  if (tlsCode != 0) {
    mbedtls_strerror(tlsCode, error.message, sizeof(error.message));
    if (error.message[0] != '\0') {
      return false;
    }
  }
  strncpy(error.message, fallbackMessage, sizeof(error.message) - 1);
  error.message[sizeof(error.message) - 1] = '\0';
  return false;
}

bool configureSocket(int socketFd, uint32_t timeoutMs, KinopioErrorState& error) {
  const int enable = 1;
  struct timeval tv;
  tv.tv_sec = static_cast<time_t>(timeoutMs / 1000);
  tv.tv_usec = static_cast<suseconds_t>((timeoutMs % 1000) * 1000);

  if (fcntl(socketFd, F_SETFL, fcntl(socketFd, F_GETFL, 0) | O_NONBLOCK) < 0) {
    return fillError(error, KinopioError::Network, 0, "socket flags failed");
  }
  if (lwip_setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
    return fillError(error, KinopioError::Network, 0, "SO_RCVTIMEO failed");
  }
  if (lwip_setsockopt(socketFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
    return fillError(error, KinopioError::Network, 0, "SO_SNDTIMEO failed");
  }
  if (lwip_setsockopt(socketFd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable)) < 0) {
    return fillError(error, KinopioError::Network, 0, "TCP_NODELAY failed");
  }
  if (lwip_setsockopt(socketFd, SOL_SOCKET, SO_KEEPALIVE, &enable, sizeof(enable)) < 0) {
    return fillError(error, KinopioError::Network, 0, "SO_KEEPALIVE failed");
  }
  return true;
}

}  // namespace

void Esp32TlsUpgradeClient::copySettingsFrom(const WiFiClientSecure& source, const KinopioHubConfig& config) {
  _CA_cert = source._CA_cert;
  _cert = source._cert;
  _private_key = source._private_key;
  _pskIdent = source._pskIdent;
  _psKey = source._psKey;
  _alpn_protos = source._alpn_protos;
  _use_ca_bundle = source._use_ca_bundle;
  sslclient->handshake_timeout = source.sslclient->handshake_timeout;
  _timeout = static_cast<int>(config.connectTimeoutMs);
  _use_insecure = config.security == KinopioSecurity::TlsInsecureNoVerify || source._use_insecure;
}

bool Esp32TlsUpgradeClient::adoptConnectedSocket(int socketFd,
                                                 const IPAddress& address,
                                                 const char* host,
                                                 uint32_t timeoutMs,
                                                 KinopioErrorState& error) {
  stop();
  sslclient->socket = socketFd;
  _connected = false;
  _peek = -1;
  _lastError = 0;
  _timeout = static_cast<int>(timeoutMs);

  if (!configureSocket(socketFd, timeoutMs == 0 ? 30000 : timeoutMs, error)) {
    stop();
    return false;
  }

  mbedtls_entropy_init(&sslclient->entropy_ctx);
  int ret = mbedtls_ctr_drbg_seed(&sslclient->drbg_ctx, mbedtls_entropy_func,
                                  &sslclient->entropy_ctx,
                                  reinterpret_cast<const unsigned char*>("kinopio_nats_tls"),
                                  strlen("kinopio_nats_tls"));
  if (ret != 0) {
    stop();
    return fillError(error, KinopioError::Protocol, ret, "TLS seed failed");
  }

  ret = mbedtls_ssl_config_defaults(&sslclient->ssl_conf,
                                    MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
  if (ret != 0) {
    stop();
    return fillError(error, KinopioError::Protocol, ret, "TLS config failed");
  }

  if (_alpn_protos != nullptr) {
    ret = mbedtls_ssl_conf_alpn_protocols(&sslclient->ssl_conf, _alpn_protos);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "TLS ALPN failed");
    }
  }

  if (_use_insecure) {
    mbedtls_ssl_conf_authmode(&sslclient->ssl_conf, MBEDTLS_SSL_VERIFY_NONE);
  } else if (_CA_cert != nullptr) {
    mbedtls_x509_crt_init(&sslclient->ca_cert);
    mbedtls_ssl_conf_authmode(&sslclient->ssl_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    ret = mbedtls_x509_crt_parse(&sslclient->ca_cert,
                                 reinterpret_cast<const unsigned char*>(_CA_cert),
                                 strlen(_CA_cert) + 1);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "CA parse failed");
    }
    mbedtls_ssl_conf_ca_chain(&sslclient->ssl_conf, &sslclient->ca_cert, nullptr);
  } else if (_use_ca_bundle) {
    ret = arduino_esp_crt_bundle_attach(&sslclient->ssl_conf);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "CA bundle attach failed");
    }
  } else if (_pskIdent != nullptr && _psKey != nullptr) {
    stop();
    return fillError(error, KinopioError::Unsupported, 0, "PSK not supported");
  } else {
    stop();
    return fillError(error, KinopioError::InvalidArgument, 0, "TLS config missing CA or insecure");
  }

  if (_cert != nullptr && _private_key != nullptr) {
    mbedtls_x509_crt_init(&sslclient->client_cert);
    mbedtls_pk_init(&sslclient->client_key);
    ret = mbedtls_x509_crt_parse(&sslclient->client_cert,
                                 reinterpret_cast<const unsigned char*>(_cert),
                                 strlen(_cert) + 1);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "client cert parse failed");
    }
    ret = mbedtls_pk_parse_key(&sslclient->client_key,
                               reinterpret_cast<const unsigned char*>(_private_key),
                               strlen(_private_key) + 1, nullptr, 0);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "client key parse failed");
    }
    ret = mbedtls_ssl_conf_own_cert(&sslclient->ssl_conf, &sslclient->client_cert, &sslclient->client_key);
    if (ret != 0) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "client cert apply failed");
    }
  }

  ret = mbedtls_ssl_set_hostname(&sslclient->ssl_ctx, host != nullptr ? host : address.toString().c_str());
  if (ret != 0) {
    stop();
    return fillError(error, KinopioError::Protocol, ret, "TLS hostname failed");
  }

  mbedtls_ssl_conf_rng(&sslclient->ssl_conf, mbedtls_ctr_drbg_random, &sslclient->drbg_ctx);
  ret = mbedtls_ssl_setup(&sslclient->ssl_ctx, &sslclient->ssl_conf);
  if (ret != 0) {
    stop();
    return fillError(error, KinopioError::Protocol, ret, "TLS setup failed");
  }

  mbedtls_ssl_set_bio(&sslclient->ssl_ctx, &sslclient->socket, mbedtls_net_send, mbedtls_net_recv, nullptr);
  const uint32_t handshakeStart = millis();
  while ((ret = mbedtls_ssl_handshake(&sslclient->ssl_ctx)) != 0) {
    if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
      stop();
      return fillError(error, KinopioError::Protocol, ret, "TLS handshake failed");
    }
    if (static_cast<uint32_t>(millis() - handshakeStart) > sslclient->handshake_timeout) {
      stop();
      return fillError(error, KinopioError::Timeout, 0, "TLS handshake timeout");
    }
    delay(1);
  }

  const int verifyFlags = mbedtls_ssl_get_verify_result(&sslclient->ssl_ctx);
  if (verifyFlags != 0) {
    stop();
    return fillError(error, KinopioError::Auth, 0, "peer certificate verify failed");
  }

  _connected = true;
  return true;
}

#endif
