#pragma once
#include<memory>
#include "udp.h"

namespace SleepyDiscord {
	typedef GenericUDPClient* (*const CustomInitUDPClient)();

	class CustomUDPClient : public GenericUDPClient {
	public:
		static CustomInitUDPClient init;
		CustomUDPClient() : client(init()) {}
		inline bool connect(const std::string& to, const uint16_t port) override {
			return client->connect(to, port);
		}
		void disconnect() override { client->disconnect(); }
		inline void send(
			const uint8_t* buffer,
			size_t bufferLength,
			SendHandler handler = []() {}
		) override {
			return client->send(buffer, bufferLength, handler);
		}
		inline void sendBatch(const uint8_t* data, const size_t* sizes, size_t count) override {
			client->sendBatch(data, sizes, count);
		}
		inline void setReceiveHandler(ReceiveHandler handler) override {
			return client->setReceiveHandler(std::move(handler));
		}
		inline void unsetReceiveHandler() override {
			return client->unsetReceiveHandler();
		}
	private:
		std::unique_ptr<GenericUDPClient> client;
	};

	typedef CustomUDPClient UDPClient;
}
