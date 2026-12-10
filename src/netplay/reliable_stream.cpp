#include "netplay/reliable_stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace crackdown::netplay {
namespace {

void Put32(uint8_t* at, uint32_t v) {
  at[0] = uint8_t(v >> 24);
  at[1] = uint8_t(v >> 16);
  at[2] = uint8_t(v >> 8);
  at[3] = uint8_t(v);
}

uint32_t Get32(const uint8_t* at) {
  return uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | uint32_t(at[3]);
}

bool KnownKind(uint8_t kind) { return kind >= uint8_t(SegmentKind::kSyn) && kind <= uint8_t(SegmentKind::kRst); }

}  // namespace

std::vector<uint8_t> EncodeSegment(const Segment& segment) {
  std::vector<uint8_t> out(kSegmentHeaderBytes + segment.data.size());
  out[0] = uint8_t(segment.kind);
  out[1] = segment.from_initiator ? 1 : 0;
  Put32(out.data() + 2, segment.conn);
  Put32(out.data() + 6, segment.seq);
  Put32(out.data() + 10, segment.ack);
  if (!segment.data.empty()) std::memcpy(out.data() + kSegmentHeaderBytes, segment.data.data(), segment.data.size());
  return out;
}

std::optional<Segment> DecodeSegment(const uint8_t* data, size_t size) {
  if (size < kSegmentHeaderBytes || size > kSegmentHeaderBytes + kMaxSegmentPayload) return std::nullopt;
  if (!KnownKind(data[0]) || data[1] > 1) return std::nullopt;
  Segment segment;
  segment.kind = SegmentKind(data[0]);
  segment.from_initiator = data[1] == 1;
  segment.conn = Get32(data + 2);
  segment.seq = Get32(data + 6);
  segment.ack = Get32(data + 10);
  if (segment.conn == 0) return std::nullopt;
  segment.data.assign(data + kSegmentHeaderBytes, data + size);
  if (!segment.data.empty() && segment.kind != SegmentKind::kData) return std::nullopt;
  if (segment.kind == SegmentKind::kData && segment.data.empty()) return std::nullopt;
  return segment;
}

ReliableStream ReliableStream::Connect(uint32_t conn, double now) {
  ReliableStream stream;
  stream.conn_ = conn;
  stream.initiator_ = true;
  stream.opened_ = now;
  stream.last_progress_ = now;
  return stream;
}

ReliableStream ReliableStream::Accept(uint32_t conn, double now) {
  ReliableStream stream;
  stream.conn_ = conn;
  stream.state_ = State::kOpen;
  stream.opened_once_ = true;
  stream.opened_ = now;
  stream.last_progress_ = now;
  stream.synack_due_ = true;
  return stream;
}

void ReliableStream::Fail(uint32_t error) {
  state_ = State::kFailed;
  error_ = error;
  pending_.clear();
  inflight_.clear();
  inflight_bytes_ = 0;
  reorder_.clear();
}

void ReliableStream::UpdateRtt(double sample) {
  if (srtt_ == 0) {
    srtt_ = sample;
    rttvar_ = sample / 2;
  } else {
    rttvar_ = 0.75 * rttvar_ + 0.25 * std::abs(srtt_ - sample);
    srtt_ = 0.875 * srtt_ + 0.125 * sample;
  }
  rto_ = std::clamp(srtt_ + 4 * rttvar_, kMinRto, kMaxRto);
}

void ReliableStream::TakeAck(uint32_t ack, double now) {
  bool progressed = false;
  double sample = -1;
  while (!inflight_.empty() && inflight_.begin()->first < ack) {
    const InFlight& front = inflight_.begin()->second;
    if (!front.retransmitted) sample = now - front.sent;
    inflight_bytes_ -= front.segment.data.size();
    inflight_.erase(inflight_.begin());
    progressed = true;
  }
  if (!progressed) return;
  last_progress_ = now;
  // Karn: only a segment sent once times the path. Progress still ends the backoff.
  if (sample >= 0) UpdateRtt(sample);
  else rto_ = srtt_ > 0 ? std::clamp(srtt_ + 4 * rttvar_, kMinRto, kMaxRto) : kInitialRto;
}

void ReliableStream::TakeSack(uint32_t ack, uint32_t bits) {
  for (uint32_t i = 0; i < kSackSegments; ++i) {
    if (!(bits >> i & 1)) continue;
    const auto it = inflight_.find(ack + 1 + i);
    if (it == inflight_.end() || it->second.sacked) continue;
    it->second.sacked = true;
    highest_sacked_ = std::max(highest_sacked_, it->first);
    holes_due_ = true;
  }
}

uint32_t ReliableStream::SackBits() const {
  uint32_t bits = 0;
  for (const auto& [seq, segment] : reorder_) {
    if (seq > expected_ && seq <= expected_ + kSackSegments) bits |= 1u << (seq - expected_ - 1);
  }
  return bits;
}

void ReliableStream::Deliver(Segment segment) {
  ++expected_;
  if (eof_) return;
  if (segment.kind == SegmentKind::kFin) {
    eof_ = true;
    return;
  }
  if (received_.size() + segment.data.size() > kReceiveBufferBytes) {
    rst_due_ = true;
    Fail(kStreamReset);
    return;
  }
  received_.insert(received_.end(), segment.data.begin(), segment.data.end());
}

void ReliableStream::Receive(const Segment& segment, double now) {
  if (failed() || segment.conn != conn_) return;
  switch (segment.kind) {
    case SegmentKind::kRst:
      Fail(connecting() ? kStreamRefused : kStreamReset);
      return;
    case SegmentKind::kSyn:
      if (!initiator_) synack_due_ = true;
      return;
    case SegmentKind::kSynAck:
      if (initiator_ && connecting()) {
        state_ = State::kOpen;
        opened_once_ = true;
        last_progress_ = now;
        if (!handshake_retried_ && handshake_sent_ >= 0) UpdateRtt(now - handshake_sent_);
      }
      return;
    case SegmentKind::kAck:
      if (!connected()) return;
      TakeAck(segment.ack, now);
      TakeSack(segment.ack, segment.seq);
      return;
    case SegmentKind::kData:
    case SegmentKind::kFin:
      break;
  }
  // A lost SYNACK: the responder's first data opens the stream as well.
  if (initiator_ && connecting()) {
    state_ = State::kOpen;
    opened_once_ = true;
    last_progress_ = now;
  }
  TakeAck(segment.ack, now);
  ack_due_ = true;
  if (segment.seq < expected_ || segment.seq >= expected_ + kWindowSegments) return;
  reorder_.emplace(segment.seq, segment);
  for (auto it = reorder_.find(expected_); it != reorder_.end() && !failed(); it = reorder_.find(expected_)) {
    Segment next = std::move(it->second);
    reorder_.erase(it);
    Deliver(std::move(next));
  }
}

void ReliableStream::Flush(double now, std::vector<Segment>& out) {
  const size_t first = out.size();
  FlushInto(now, out);
  for (size_t i = first; i < out.size(); ++i) out[i].from_initiator = initiator_;
}

void ReliableStream::FlushInto(double now, std::vector<Segment>& out) {
  if (failed()) {
    if (rst_due_) out.push_back({SegmentKind::kRst, conn_, 0, 0, false, {}});
    rst_due_ = false;
    return;
  }
  if (connecting()) {
    if (now - opened_ >= kDeadSeconds) {
      Fail(kStreamTimedOut);
      return;
    }
    if (handshake_sent_ < 0 || now - handshake_sent_ >= rto_) {
      if (handshake_sent_ >= 0) {
        handshake_retried_ = true;
        rto_ = std::min(rto_ * 2, kMaxRto);
      }
      handshake_sent_ = now;
      out.push_back({SegmentKind::kSyn, conn_, 0, 0, false, {}});
    }
    return;
  }
  if (synack_due_) {
    synack_due_ = false;
    out.push_back({SegmentKind::kSynAck, conn_, 0, 0, false, {}});
  }
  if (!inflight_.empty() && now - last_progress_ >= kDeadSeconds) {
    rst_due_ = true;
    Fail(kStreamTimedOut);
    FlushInto(now, out);
    return;
  }
  // The receiver acknowledges every segment, so with out-of-order data held it reports it even when data goes too.
  const auto piggybacked = [&] {
    if (reorder_.empty()) ack_due_ = false;
  };
  const auto resend = [&](InFlight& flight) {
    flight.sent = now;
    flight.retransmitted = true;
    flight.segment.ack = expected_;
    out.push_back(flight.segment);
    piggybacked();
  };
  if (!inflight_.empty() && now - inflight_.begin()->second.sent >= rto_) {
    uint32_t resent = 0;
    for (auto& [seq, flight] : inflight_) {
      if (flight.sacked) continue;
      if (resent++ == kMaxRetransmitPerFlush) break;
      resend(flight);
    }
    rto_ = std::min(rto_ * 2, kMaxRto);
    holes_due_ = false;
  }
  if (holes_due_) {
    holes_due_ = false;
    const double wait = std::max(srtt_, 0.01);
    uint32_t resent = 0;
    for (auto& [seq, flight] : inflight_) {
      if (seq >= highest_sacked_ || resent == kMaxRetransmitPerFlush) break;
      if (flight.sacked || now - flight.sent < wait) continue;
      ++resent;
      resend(flight);
    }
  }
  const auto start_flight = [&](Segment segment) {
    if (inflight_.empty()) last_progress_ = now;
    inflight_bytes_ += segment.data.size();
    out.push_back(segment);
    inflight_.emplace(segment.seq, InFlight{std::move(segment), now, false, false});
    piggybacked();
  };
  while (inflight_.size() < kWindowSegments && !pending_.empty()) {
    const size_t n = std::min(pending_.size(), kMaxSegmentPayload);
    Segment segment{SegmentKind::kData, conn_, next_seq_++, expected_, false, {}};
    segment.data.assign(pending_.begin(), pending_.begin() + std::ptrdiff_t(n));
    pending_.erase(pending_.begin(), pending_.begin() + std::ptrdiff_t(n));
    start_flight(std::move(segment));
  }
  if (close_queued_ && !fin_sent_ && pending_.empty() && inflight_.size() < kWindowSegments) {
    fin_sent_ = true;
    start_flight({SegmentKind::kFin, conn_, next_seq_++, expected_, false, {}});
  }
  if (ack_due_) {
    ack_due_ = false;
    out.push_back({SegmentKind::kAck, conn_, SackBits(), expected_, false, {}});
  }
}

size_t ReliableStream::Write(const uint8_t* data, size_t size) {
  if (!connected() || close_queued_) return 0;
  const size_t room = kSendBufferBytes - std::min(kSendBufferBytes, queued_bytes());
  const size_t n = std::min(size, room);
  pending_.insert(pending_.end(), data, data + n);
  return n;
}

size_t ReliableStream::Read(uint8_t* out, size_t max) {
  const size_t n = std::min(max, received_.size());
  std::copy_n(received_.begin(), n, out);
  received_.erase(received_.begin(), received_.begin() + std::ptrdiff_t(n));
  return n;
}

void ReliableStream::Close() {
  if (failed()) return;
  if (connecting()) {
    rst_due_ = handshake_sent_ >= 0;
    Fail(0);
    return;
  }
  close_queued_ = true;
}

void ReliableStream::Abort() {
  if (failed()) return;
  rst_due_ = connected() || handshake_sent_ >= 0;
  Fail(kStreamReset);
}

void ReliableStream::Lose(uint32_t error) {
  if (!failed()) Fail(error);
  rst_due_ = false;
}

bool ReliableStream::finished() const {
  if (failed()) return !rst_due_;
  return fin_sent_ && inflight_.empty() && !synack_due_ && !ack_due_;
}

}  // namespace crackdown::netplay
