#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

namespace crackdown::netplay {

// The game's TCP connections (port 1002 gameplay, 7940 join-in-progress) carried as ordered, acknowledged segments
// over the same per-peer datagram path as its VDP traffic.
enum class SegmentKind : uint8_t {
  kSyn = 1,
  kSynAck = 2,
  kData = 3,
  kAck = 4,
  kFin = 5,
  kRst = 6,
};

struct Segment {
  SegmentKind kind = SegmentKind::kAck;
  uint32_t conn = 0;
  uint32_t seq = 0;  // an ACK's seq holds which of the 32 segments after `ack` the receiver already has
  uint32_t ack = 0;
  // Connection ids are chosen by the side that connects, so the two directions of a pair never collide.
  bool from_initiator = false;
  std::vector<uint8_t> data;
};

inline constexpr size_t kSegmentHeaderBytes = 14;
inline constexpr size_t kMaxSegmentPayload = 1200;

std::vector<uint8_t> EncodeSegment(const Segment& segment);
std::optional<Segment> DecodeSegment(const uint8_t* data, size_t size);

// Winsock errors a stream reports.
inline constexpr uint32_t kStreamReset = 10054;     // WSAECONNRESET
inline constexpr uint32_t kStreamTimedOut = 10060;  // WSAETIMEDOUT
inline constexpr uint32_t kStreamRefused = 10061;   // WSAECONNREFUSED

class ReliableStream {
 public:
  // In flight at once, and how long a peer may leave sent data unacknowledged before the stream is lost.
  static constexpr uint32_t kWindowSegments = 64;
  static constexpr double kDeadSeconds = 10.0;
  static constexpr double kInitialRto = 0.2;
  static constexpr double kMinRto = 0.1;
  static constexpr double kMaxRto = 2.0;
  // The game keeps at most 0x28000 bytes queued per connection; these leave room for that and fail a peer past it.
  static constexpr size_t kSendBufferBytes = 512 * 1024;
  static constexpr size_t kReceiveBufferBytes = 1024 * 1024;
  static constexpr uint32_t kMaxRetransmitPerFlush = 16;
  static constexpr uint32_t kSackSegments = 32;

  static ReliableStream Connect(uint32_t conn, double now);
  static ReliableStream Accept(uint32_t conn, double now);

  void Receive(const Segment& segment, double now);
  // What to send now: the handshake, new data within the window, retransmits that are due and a pending ACK.
  void Flush(double now, std::vector<Segment>& out);

  // Bytes taken, at most `size`; 0 when the send buffer is full or the stream no longer sends.
  size_t Write(const uint8_t* data, size_t size);
  size_t Read(uint8_t* out, size_t max);

  // Sends what is queued, then a FIN.
  void Close();
  void Abort();
  // The peer is gone (left the session or its transport was lost).
  void Lose(uint32_t error);

  uint32_t conn() const { return conn_; }
  bool initiator() const { return initiator_; }
  bool connecting() const { return state_ == State::kConnecting; }
  bool connected() const { return state_ == State::kOpen; }
  bool failed() const { return state_ == State::kFailed; }
  // It reached the open state at some point: a failure after that is a lost connection, not a failed connect.
  bool opened() const { return opened_once_; }
  uint32_t error() const { return error_; }
  bool eof() const { return eof_; }
  bool readable() const { return !received_.empty() || eof_ || failed(); }
  bool writable() const { return connected() && !close_queued_ && queued_bytes() < kSendBufferBytes; }
  size_t available() const { return received_.size(); }
  // Nothing left to deliver or acknowledge; the owner may drop it once the game has closed it.
  bool finished() const;

 private:
  enum class State { kConnecting, kOpen, kFailed };
  struct InFlight {
    Segment segment;
    double sent = 0;
    bool retransmitted = false;
    bool sacked = false;
  };

  void FlushInto(double now, std::vector<Segment>& out);
  size_t queued_bytes() const { return pending_.size() + inflight_bytes_; }
  void Fail(uint32_t error);
  void TakeAck(uint32_t ack, double now);
  void TakeSack(uint32_t ack, uint32_t bits);
  uint32_t SackBits() const;
  void Deliver(Segment segment);
  void UpdateRtt(double sample);

  uint32_t conn_ = 0;
  State state_ = State::kConnecting;
  bool initiator_ = false;
  bool opened_once_ = false;
  uint32_t error_ = 0;
  double opened_ = 0;
  double handshake_sent_ = -1;
  bool handshake_retried_ = false;
  bool synack_due_ = false;

  std::deque<uint8_t> pending_;
  std::map<uint32_t, InFlight> inflight_;
  size_t inflight_bytes_ = 0;
  uint32_t next_seq_ = 1;
  bool close_queued_ = false;
  bool fin_sent_ = false;
  bool rst_due_ = false;
  double rto_ = kInitialRto;
  double srtt_ = 0;
  double rttvar_ = 0;
  double last_progress_ = 0;
  uint32_t highest_sacked_ = 0;
  bool holes_due_ = false;

  uint32_t expected_ = 1;
  std::map<uint32_t, Segment> reorder_;
  std::deque<uint8_t> received_;
  bool eof_ = false;
  bool ack_due_ = false;
};

}  // namespace crackdown::netplay
