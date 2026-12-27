#pragma once
#include <vector>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <list>
#if (!defined(NONEXISTENT_OPUS) && !defined(SLEEPY_DISCORD_CMAKE)) || defined(EXISTENT_OPUS)
#include <opus.h>
#endif
#include "udp_client.h"
#include "snowflake.h"
#include "server.h"
#include "channel.h"
#include "message_receiver.h"
#include "timer.h"
#include "custom_opus_decoder.h"
#include <swiscord/dave_session.hpp>

namespace SleepyDiscord {
	using AudioSample = int16_t;

	class BaseDiscordClient;
	class VoiceConnection;

	class BaseVoiceEventHandler {
	public:
		virtual ~BaseVoiceEventHandler() = default;
		virtual void onClosed(VoiceConnection&, int) {}
		virtual void onCryptoState(VoiceConnection&, unsigned int, bool) {}

		virtual void onStreamSignal(VoiceConnection&, unsigned int, const std::string&) {}

		virtual void onReady(VoiceConnection&) {}
		virtual void onSpeaking(VoiceConnection&) {}
		virtual void onEndSpeaking(VoiceConnection&) {}
		virtual void onFinishedSpeaking(VoiceConnection&) {}
		virtual void onHeartbeat(VoiceConnection&) {}
		virtual void onHeartbeatAck(VoiceConnection&, const time_t) {}
	};

	struct VoiceContext {
		friend VoiceConnection;
		friend BaseDiscordClient;
	public:
		inline Snowflake<Channel> getChannelID() const {
			return channelID;
		}

		inline Snowflake<Server> getServerID() const {
			return serverID;
		}

		inline bool operator==(const VoiceContext& right) {
			return this == &right;
		}

		inline void setVoiceHandler(BaseVoiceEventHandler* source) {
			eventHandler = std::unique_ptr<BaseVoiceEventHandler>(source);
		}

		inline const bool hasVoiceHandler() const {
			return eventHandler != nullptr;
		}

		inline BaseVoiceEventHandler& getVoiceHandler() {
			return *(eventHandler.get());
		}

		template<class EventHandler, class... Types>
		inline void startVoiceHandler(Types&&... arguments) {
			setVoiceHandler(new EventHandler(std::forward<Types>(arguments)...));
		}

		std::string sessionID = "";
		std::string endpoint = "";
		std::string token;

		// A Go Live stream is a second voice connection with its own RTC server.
		// serverID/channelID keep naming the guild and the voice channel.
		bool goLive = false;
		std::string streamKey;
		std::string rtcServerID;

		// A private call has no server, only its channel.
		inline bool isPrivate() const { return serverID.string().empty(); }

		// server_id used on the voice websocket.
		inline const std::string& signalingServerID() const {
			return goLive ? rtcServerID : isPrivate() ? channelID.string() : serverID.string();
		}

		// How the Gateway wants the server written.
		static inline std::string guildField(const Snowflake<Server>& server) {
			return server.string().empty() ? "null" : "\"" + server.string() + "\"";
		}

		// Channel naming the DAVE group: streams use rtc_server_id - 1.
		// 0 is invalid and makes the encryption setup fail closed.
		inline uint64_t daveChannelID() const {
			if (!goLive) return static_cast<uint64_t>(channelID.number());
			uint64_t id = 0;
			if (rtcServerID.empty() || rtcServerID.size() > 19) return 0;
			for (const char c : rtcServerID) {
				if (c < '0' || c > '9') return 0;
				id = id * 10 + static_cast<uint64_t>(c - '0');
			}
			return id ? id - 1 : 0;
		}

	private:
		VoiceContext(Snowflake<Server> _serverID, Snowflake<Channel> _channelID, BaseVoiceEventHandler* _eventHandler) :
			serverID(_serverID), channelID(_channelID), eventHandler(_eventHandler)
		{}

		Snowflake<Server> serverID;
		Snowflake<Channel> channelID;
		std::unique_ptr<BaseVoiceEventHandler> eventHandler;
	};

	enum AudioSourceType {
		AUDIO_BASE_TYPE,
		AUDIO_CONTAINER,
	};

	class VoiceConnection;

	struct AudioTransmissionDetails {
	public:
		inline VoiceContext& context() {
			return _context;
		}

		inline uint32_t ssrc() const {
			return _ssrc;
		}

		inline std::size_t amountSentSinceLastTime() {
			return _amountSentSinceLastTime;
		}

		static inline constexpr int bitrate() {
			return 48000;
		}

		static inline constexpr int channels() {
			return 2;
		}

		static inline constexpr std::size_t proposedLengthOfTime() {
			return 20;
		}

		static inline constexpr std::size_t proposedLength() {
			return static_cast<std::size_t>(
				bitrate() * channels() * (
					static_cast<float>(proposedLengthOfTime()) / 1000 /*millisecond conversion*/
				)
			);
		}

	private:
		friend VoiceConnection;
		AudioTransmissionDetails(
			VoiceContext& con,
			uint32_t ssrc,
			const std::size_t amo
		) :
			_context(con),
			_ssrc(ssrc),
			_amountSentSinceLastTime(amo)
		{ }

		VoiceContext& _context;
		uint32_t _ssrc;
		const std::size_t _amountSentSinceLastTime;
	};

	struct BaseAudioSource {
		BaseAudioSource() : type(AUDIO_BASE_TYPE) {}
		BaseAudioSource(AudioSourceType typ) : type(typ) {}
		virtual inline bool isOpusEncoded() { return false; }
		const AudioSourceType type;
		virtual ~BaseAudioSource() {}
		//This function below is here in case the user uses this class
		virtual void read(AudioTransmissionDetails& /*details*/, int16_t*& /*buffer*/, std::size_t& /*length*/) {};
		virtual bool frameAvailable() {
			return false;
		}
	};

	struct BaseAudioOutput {
		BaseAudioOutput() {}
		virtual ~BaseAudioOutput() {}
		virtual void write(std::vector<AudioSample>& audio, AudioTransmissionDetails& details) {}
		private:
		friend VoiceConnection;
	};

	struct AudioTimer {
		Timer timer;
		time_t nextTime = 0;
		void stop() {
			if (timer.isValid())
				timer.stop();
		}
	};

	class VoiceConnection : public GenericMessageReceiver {
	public:
		VoiceConnection(BaseDiscordClient* client, VoiceContext& _context);
		VoiceConnection(VoiceConnection&&) = default;

		// The UDP worker uses other members: join it before they are destroyed.
		~VoiceConnection() { UDP.disconnect(); }

		inline bool operator==(const VoiceConnection& right) {
			return this == &right;
		}

		inline const bool isReady() {
			return (state & State::ABLE) == State::ABLE;
		}

		inline void setAudioSource(BaseAudioSource*& source) {
			audioSource = std::unique_ptr<BaseAudioSource>(source);
		}

		inline const bool hasAudioSource() {
			return audioSource != nullptr;
		}

		inline BaseAudioSource& getAudioSource() {
			return *(audioSource.get());
		}

		/*To do there might be a way to prevent code reuse here*/

		inline void setAudioOutput(BaseAudioOutput*& output) {
			std::lock_guard<std::mutex> lock(audioOutputLock);
			audioOutput = std::unique_ptr<BaseAudioOutput>(output);
		}

		inline const bool hasAudioOutput() {
			std::lock_guard<std::mutex> lock(audioOutputLock);
			return audioOutput != nullptr;
		}

		inline BaseAudioOutput& getAudioOutput() {
			std::lock_guard<std::mutex> lock(audioOutputLock);
			return *(audioOutput.get());
		}

		//=== startSpeaking functions ===

		void startSpeaking();

		inline void startSpeaking(BaseAudioSource* source) {
			setAudioSource(source);
			startSpeaking();
		}

		template<class AudioSource, class... Types>
		inline void startSpeaking(Types&&... arguments) {
			startSpeaking(new AudioSource(std::forward<Types>(arguments)...));
		}

		//=== startListening ===

		void startListening();

		inline BaseDiscordClient& getDiscordClient() {
			return *origin;
		}

		inline BaseDiscordClient& getOrigin() {
			return getDiscordClient();
		}

		inline VoiceContext& getContext() {
			return context;
		}

		void speak(AudioSample*& audioData, const std::size_t& length, bool isOpus);

		void setVideoEnabled(bool enabled, int width = 640, int height = 360, int framerate = 10);
		inline bool isVideoEnabled() const { return videoEnabled; }
		// A key frame is a burst: the longer the pause between its groups, the more
		// room for whoever shares the processor and the network with us.
		inline void setVideoPause(unsigned milliseconds) { videoPauseMs = milliseconds; }
		void sendVideoFrame(
			const uint8_t* annexBFrame,
			std::size_t length,
			std::size_t spsLen,
			std::size_t ppsLen,
			uint32_t timestamp90k
		);

		// One Opus packet of 20 ms that goes with the video of a stream. Times are on
		// the video's timeline: timestamp48k may drift from mediaUs, the exact one.
		void sendStreamAudio(const uint8_t* opus, std::size_t length, uint32_t timestamp48k, uint64_t mediaUs);

		void disconnect();
		void flushPendingUDP();

		// Outgoing video and the RTCP feedback for it. RTCP packet types are
		// readable without decryption; payloads are ignored.
		struct MediaStats {
			std::atomic<uint32_t> frames{0}, notEncrypted{0}, packets{0};
			std::atomic<uint32_t> receiverReports{0}, nacks{0}, keyframeRequests{0}, transportFeedback{0}, otherPackets{0};
			std::atomic<uint32_t> encryptUs{0}, sendUs{0}; // totals
			// Lost (as reported by the server), asked again, sent again, unreadable feedback.
			std::atomic<uint32_t> lost{0}, requested{0}, resent{0}, unreadable{0};
			// When the packets reached the server: the longest silence since the last
			// time it was read, and how many never did.
			mutable std::atomic<uint32_t> silenceMs{0};
			std::atomic<uint32_t> missing{0};
			int64_t lastArrival = 0; // in units of 250 us, by the server's clock
		};
		inline const MediaStats& getMediaStats() const { return *mediaStats; }
		void watchMediaFeedback();
		static void readArrivals(MediaStats& stats, const uint8_t* packet, std::size_t length);

		inline std::map<int64_t, uint32_t> copyUserSSRCs() {
		  std::lock_guard<std::mutex> lock(ssrcLock);
		  return userSSRCs;
		}

		inline const std::map<int64_t, uint32_t>& getUserSSRCs() const {
		  return userSSRCs;
		}

		// A connection can die without an error: ask, and see if Discord answers.
		void probe();
		bool isUnresponsive() const;

	private:
		friend BaseDiscordClient;

		void initialize() override;
		void processStream(JsonInputStream &is) override {}
		void processMessage(const std::string &message) override;
		void processBinaryMessage(const uint8_t *message, size_t length) override;
		void processCloseCode(const int16_t code) override;
		void enableAudioIfReady();
		void waitForOthers();
		void enterAlone();
		void notifyCryptoState(unsigned int opcode);
		void failEncryption();
		std::string leaveMessage() const;

		enum VoiceOPCode {
			IDENTIFY            = 0,  //client begin a voice websocket connection
			SELECT_PROTOCOL     = 1,  //client select the voice protocol
			READY               = 2,  //server complete the websocket handshake
			HEARTBEAT           = 3,  //client keep the websocket connection alive
			SESSION_DESCRIPTION = 4,  //server describe the session
			SPEAKING            = 5,  //both   indicate which users are speaking
			HEARTBEAT_ACK       = 6,  //server sent immediately following a received client heartbeat
			RESUME              = 7,  //client resume a connection
			HELLO               = 8,  //server the continuous interval in milliseconds after which the client should send a heartbeat
			RESUMED             = 9,  //server acknowledge Resume
			CLIENT_DISCONNECT   = 13  //server a client has disconnected from the voice channel
		};

		enum State : uint8_t {
			NOT_CONNECTED = 0 << 0,
			CONNECTED     = 1 << 0,
			OPEN          = 1 << 1,
			AUDIO_ENABLED = 1 << 2,
			SENDING_AUDIO = 1 << 3,

			CAN_ENCODE    = 1 << 6,
			CAN_DECODE    = 1 << 7,

			ABLE          = CONNECTED | OPEN | AUDIO_ENABLED,
		};

#ifdef NONEXISTENT_OPUS
		using OpusEncoder = void;
		using OpusDecoder = void;
#endif

		BaseDiscordClient* origin;
		VoiceContext& context;
		UDPClient UDP;
		time_t heartbeatInterval = 0;
		int64_t heartbeatPending = -1;  //monotonic ms of the oldest unanswered heartbeat
		static int64_t monotonicMs();
		uint32_t sSRC;
		uint32_t videoSSRC = 0;
		uint32_t rtxSSRC = 0;
		uint16_t port;
		Timer heart;
		Timer aloneTimer;
		bool enteredAlone = false;
		uint64_t keepAlives = 0;
		State state = State::NOT_CONNECTED;
		int16_t numOfPacketsSent = 0;
		std::unique_ptr<BaseAudioSource> audioSource;
		std::unique_ptr<BaseAudioOutput> audioOutput;
		std::mutex audioOutputLock;
		AudioTimer speechTimer;
		AudioTimer listenTimer;
		std::size_t samplesSentLastTime = 0;
		time_t nextTime = 0;
		OpusEncoder *encoder = nullptr;
		std::map<int64_t, uint32_t> userSSRCs;
		std::mutex decodersLock;
		std::map<uint32_t, std::unique_ptr<CustomOpusDecoder>> decoders;
		uint16_t sequence = 0;
		uint16_t videoSequence = 0;
		uint16_t transportSequence = 0;
		uint32_t timestamp = 0;
		uint32_t encryptNonce = 0;
		uint32_t videoOctets = 0;
		time_t lastSenderReport = 0;
		int lastVoiceSequence = -1;
		bool audioStarted = false;
		bool videoEnabled = false;
		bool encryptionFailed = false;
		std::unique_ptr<Swiscord::DaveSession> dave;
		std::mutex ssrcLock;
		std::mutex protocolLock;
		std::mutex rtpSendLock;
		// Stream packets leave in groups of videoGroup, as they are paced.
		static constexpr std::size_t videoGroup = 12;
		std::atomic<unsigned> videoPauseMs{1}; // between two groups
		std::vector<uint8_t> videoBatch;
		std::vector<std::size_t> videoBatchSizes;
		void flushVideoBatch();
		// Recent stream packets, about a second, to answer NACKs (RFC 4585) with
		// RTX packets (RFC 4588). Guarded by rtpSendLock.
		struct SentVideoPacket {
			uint32_t timestamp90k;
			uint32_t resentAt;
			uint16_t sequence;
			uint16_t length;
			bool marker;
			uint8_t payload[1152];
		};
		static constexpr std::size_t videoHistorySize = 512; // divides 65536
		std::unique_ptr<SentVideoPacket[]> videoHistory;
		uint16_t rtxSequence = 0;
		// Sender reports put audio and video on one clock, for lip sync.
		int64_t mediaEpochUs = 0;
		uint64_t videoTicks = 0, audioMediaUs = 0;
		uint32_t audioPackets = 0, audioOctets = 0;
		time_t lastAudioReport = 0;
		std::size_t buildVideoPacket(const uint8_t* payload, std::size_t payloadLen,
			uint32_t timestamp90k, bool marker, uint16_t sequenceNumber, bool repair, uint8_t* packet,
			uint16_t repairedSequence = 0);
		void resendVideoPacket(uint16_t lostSequence);
		void handleMediaFeedback(const std::vector<uint8_t>& data);
		std::string pendingProtocol;
		std::unique_ptr<MediaStats> mediaStats = std::make_unique<MediaStats>();

		#define SECRET_KEY_SIZE 32
		unsigned char secretKey[SECRET_KEY_SIZE];
		static constexpr int nonceSize = 24;
		static constexpr int rtpHeaderLength = 12;
		static constexpr uint16_t discordRTPExtension = 0xBEDE;

		size_t silenceCounter = 0;
		bool wasPreviouslySpeaking = false;
		time_t lastTimeSentSpeakingState = 0;

		//to do use this for events
		template<class... Types>
		inline void callEvent(void (BaseVoiceEventHandler::*member)(Types...), Types&&... arguments){
			if(context.eventHandler != nullptr)
				((*context.eventHandler).*member)(arguments...);
		}
		void heartbeat();
		void send_heartbeat(bool includeUDP);
		inline void scheduleNextTime(AudioTimer& timer, TimedTask code, const time_t interval);
		inline void stopSpeaking() {
			state = static_cast<State>(state & ~SENDING_AUDIO);
		}
		void sendSpeaking(bool isNowSpeaking);
		void speak();
		void sendAudioData(
			uint8_t*& encodedAudioData,
			const std::size_t & length,
			const std::size_t & frameSize
		);
		void sendVideoRtpPacket(
			const uint8_t* payload,
			std::size_t payloadLen,
			uint32_t timestamp90k,
			bool marker
		);
		void sendVideoSenderReport(uint32_t ssrc, uint32_t timestamp90k);
		void sendSenderReport(uint32_t ssrc, uint32_t timestamp, uint64_t mediaUs, uint32_t packetCount, uint32_t octets);
		void packetizeAndSendNal(
			const uint8_t* nal,
			std::size_t nalLen,
			uint32_t timestamp90k,
			bool isLastNal,
			std::size_t& packetsInBurst
		);
		void processIncomingAudio(const std::vector<uint8_t>& data);
		void ipDiscovery(const std::vector<uint8_t>& iPDiscovery);

		int getPayloadOffset(const uint8_t* data, int csrcLength) const;
		size_t getRTPOffset(const uint8_t* data) const;
	};

	struct BasicAudioSourceForContainers : public BaseAudioSource {
		BasicAudioSourceForContainers() : BaseAudioSource(AUDIO_CONTAINER) {}
		void read(AudioTransmissionDetails& /*details*/, int16_t*& /*buffer*/, std::size_t& /*length*/) override {}
		virtual void speak(
			VoiceConnection& connection,
			AudioTransmissionDetails& details,
			std::size_t& length
		) = 0;
	};

	template<class _Container>
	struct AudioSource : public BasicAudioSourceForContainers {
	public:
		using Container = _Container;
		AudioSource() : BasicAudioSourceForContainers() {}
		virtual void read(AudioTransmissionDetails& details, Container& target) {};
	private:
		friend VoiceConnection;
		void speak(
			VoiceConnection& connection,
			AudioTransmissionDetails& details,
			std::size_t& length
		) override {
			read(details, containedAudioData);
			int16_t* audioBuffer = containedAudioData.data();
			length = containedAudioData.size();
			connection.speak(audioBuffer, length, isOpusEncoded());
		}
	protected:
		Container containedAudioData;
	};

	struct AudioVectorSource : public AudioSource<std::vector<AudioSample>> {
	public:
		AudioVectorSource() : AudioSource<std::vector<AudioSample>>() {
			containedAudioData.resize(AudioTransmissionDetails::proposedLength());
		}
	};

	using AudioPointerSource = BaseAudioSource;
}
