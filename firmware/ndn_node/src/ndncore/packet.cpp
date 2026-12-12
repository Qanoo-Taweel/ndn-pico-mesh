#include "packet.h"
#include "sha256.h"
#include <string.h>
#include <stdio.h>

namespace ndn {

// ---------------- Name ----------------

bool Name::append(const uint8_t* comp, size_t n) {
  tlv::Encoder e(buf_ + len_, MAX_NAME_LEN - len_);
  e.writeTlv(tlv::GenericNameComponent, comp, n);
  if (!e.ok()) return false;
  len_ += e.size();
  return true;
}

bool Name::append(const char* s) { return append((const uint8_t*)s, strlen(s)); }

bool Name::appendNumber(uint32_t n) {
  char tmp[12];
  snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)n);
  return append(tmp);
}

bool Name::setValue(const uint8_t* v, size_t n) {
  if (n > MAX_NAME_LEN) return false;
  memcpy(buf_, v, n);
  len_ = n;
  // validate: every element must be a well-formed TLV
  tlv::Decoder d(buf_, len_);
  uint32_t t; const uint8_t* p; size_t l;
  while (!d.atEnd()) if (!d.read(t, p, l)) { len_ = 0; return false; }
  return true;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool Name::fromUri(const char* uri) {
  len_ = 0;
  if (strncmp(uri, "ndn:", 4) == 0) uri += 4;
  const char* p = uri;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    uint8_t comp[MAX_NAME_LEN];
    size_t n = 0;
    while (*p && *p != '/') {
      if (n >= sizeof(comp)) return false;
      if (*p == '%' && hexval(p[1]) >= 0 && hexval(p[2]) >= 0) {
        comp[n++] = (uint8_t)(hexval(p[1]) * 16 + hexval(p[2]));
        p += 3;
      } else {
        comp[n++] = (uint8_t)*p++;
      }
    }
    if (!append(comp, n)) return false;
  }
  return true;
}

size_t Name::toUri(char* out, size_t cap) const {
  size_t o = 0;
  auto put = [&](char c) { if (o + 1 < cap) out[o++] = c; };
  tlv::Decoder d(buf_, len_);
  uint32_t t; const uint8_t* v; size_t l;
  if (len_ == 0) put('/');
  while (!d.atEnd() && d.read(t, v, l)) {
    put('/');
    for (size_t i = 0; i < l; i++) {
      char c = (char)v[i];
      bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '-' || c == '.' || c == '_' || c == '~';
      if (plain) put(c);
      else { const char* hx = "0123456789ABCDEF"; put('%'); put(hx[v[i] >> 4]); put(hx[v[i] & 15]); }
    }
  }
  if (cap) out[o] = 0;
  return o;
}

size_t Name::componentCount() const {
  tlv::Decoder d(buf_, len_);
  uint32_t t; const uint8_t* v; size_t l; size_t n = 0;
  while (!d.atEnd() && d.read(t, v, l)) n++;
  return n;
}

bool Name::component(size_t i, const uint8_t*& p, size_t& n) const {
  tlv::Decoder d(buf_, len_);
  uint32_t t; size_t k = 0;
  while (!d.atEnd() && d.read(t, p, n)) { if (k++ == i) return true; }
  return false;
}

Name Name::prefix(size_t nComps) const {
  Name r;
  tlv::Decoder d(buf_, len_);
  uint32_t t; const uint8_t* v; size_t l; size_t k = 0;
  const uint8_t* start = buf_;
  size_t endOff = 0;
  while (k < nComps && !d.atEnd() && d.read(t, v, l)) { endOff = (v + l) - start; k++; }
  memcpy(r.buf_, buf_, endOff);
  r.len_ = endOff;
  return r;
}

bool Name::isPrefixOf(const Name& o) const {
  // Component boundaries align because both are sequences of whole TLVs; checking that
  // our bytes are a byte prefix of theirs AND end on a component boundary of theirs is enough.
  if (len_ > o.len_ || memcmp(buf_, o.buf_, len_) != 0) return false;
  if (len_ == o.len_) return true;
  tlv::Decoder d(o.buf_, o.len_);
  uint32_t t; const uint8_t* v; size_t l;
  while (!d.atEnd() && d.read(t, v, l)) {
    size_t off = (v + l) - o.buf_;
    if (off == len_) return true;
    if (off > len_) return false;
  }
  return false;
}

bool Name::operator==(const Name& o) const {
  return len_ == o.len_ && memcmp(buf_, o.buf_, len_) == 0;
}

uint32_t Name::hash() const {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len_; i++) { h ^= buf_[i]; h *= 16777619u; }
  return h;
}

// ---------------- Interest ----------------

size_t Interest::encode(uint8_t* out, size_t cap) const {
  uint8_t body[MAX_PACKET];
  tlv::Encoder b(body, sizeof(body));
  b.writeTlv(tlv::Name, name.value(), name.valueLen());
  if (canBePrefix) b.writeEmpty(tlv::CanBePrefix);
  if (mustBeFresh) b.writeEmpty(tlv::MustBeFresh);
  uint8_t nb[4] = {(uint8_t)(nonce >> 24), (uint8_t)(nonce >> 16), (uint8_t)(nonce >> 8), (uint8_t)nonce};
  b.writeTlv(tlv::Nonce, nb, 4);
  if (lifetimeMs != 4000) b.writeNni(tlv::InterestLifetime, lifetimeMs);  // 4000 ms is the spec default
  if (hasHopLimit) b.writeTlv(tlv::HopLimit, &hopLimit, 1);
  if (!b.ok()) return 0;
  tlv::Encoder e(out, cap);
  e.writeTlv(tlv::Interest, body, b.size());
  return e.ok() ? e.size() : 0;
}

bool Interest::decode(const uint8_t* wire, size_t len) {
  tlv::Decoder outer(wire, len);
  uint32_t t; const uint8_t* v; size_t l;
  if (!outer.read(t, v, l) || t != tlv::Interest) return false;
  *this = Interest();
  lifetimeMs = 4000;
  bool haveName = false, haveNonce = false;
  tlv::Decoder d(v, l);
  uint32_t ct; const uint8_t* cv; size_t cl;
  while (!d.atEnd()) {
    if (!d.read(ct, cv, cl)) return false;
    bool ok = true;
    switch (ct) {
      case tlv::Name: if (!name.setValue(cv, cl)) return false; haveName = true; break;
      case tlv::CanBePrefix: canBePrefix = true; break;
      case tlv::MustBeFresh: mustBeFresh = true; break;
      case tlv::Nonce:
        if (cl != 4) return false;
        nonce = (uint32_t)cv[0] << 24 | (uint32_t)cv[1] << 16 | (uint32_t)cv[2] << 8 | cv[3];
        haveNonce = true; break;
      case tlv::InterestLifetime: lifetimeMs = (uint32_t)tlv::decodeNni(cv, cl, ok); break;
      case tlv::HopLimit: if (cl != 1) return false; hasHopLimit = true; hopLimit = cv[0]; break;
      default:
        // Unknown non-critical elements are ignored. Critical = type <= 31 or odd (spec 1.3).
        if (ct <= 31 || (ct & 1)) return false;
    }
    if (!ok) return false;
  }
  return haveName && haveNonce;  // our forwarder requires a Nonce on the network
}

// ---------------- Data ----------------

size_t Data::encode(uint8_t* out, size_t cap) const {
  // Signed portion = Name, MetaInfo, Content, SignatureInfo
  uint8_t body[MAX_PACKET];
  tlv::Encoder b(body, sizeof(body));
  b.writeTlv(tlv::Name, name.value(), name.valueLen());
  uint8_t meta[8];
  tlv::Encoder m(meta, sizeof(meta));
  m.writeNni(tlv::FreshnessPeriod, freshnessMs);
  b.writeTlv(tlv::MetaInfo, meta, m.size());
  b.writeTlv(tlv::Content, content, contentLen);
  const uint8_t sigInfo[3] = {tlv::SignatureType, 1, 0};  // DigestSha256
  b.writeTlv(tlv::SignatureInfo, sigInfo, sizeof(sigInfo));
  if (!b.ok()) return 0;
  uint8_t digest[32];
  Sha256::hash(body, b.size(), digest);
  b.writeTlv(tlv::SignatureValue, digest, 32);
  if (!b.ok()) return 0;
  tlv::Encoder e(out, cap);
  e.writeTlv(tlv::Data, body, b.size());
  return e.ok() ? e.size() : 0;
}

bool Data::decode(const uint8_t* wire, size_t len) {
  tlv::Decoder outer(wire, len);
  uint32_t t; const uint8_t* v; size_t l;
  if (!outer.read(t, v, l) || t != tlv::Data) return false;
  *this = Data();
  freshnessMs = 0;
  bool haveName = false;
  const uint8_t* signedEnd = nullptr;
  const uint8_t* sigValue = nullptr;
  size_t sigLen = 0;
  uint8_t sigType = 0xFF;
  tlv::Decoder d(v, l);
  uint32_t ct; const uint8_t* cv; size_t cl;
  while (!d.atEnd()) {
    if (!d.read(ct, cv, cl)) return false;
    bool ok = true;
    switch (ct) {
      case tlv::Name: if (!name.setValue(cv, cl)) return false; haveName = true; break;
      case tlv::MetaInfo: {
        tlv::Decoder md(cv, cl);
        uint32_t mt; const uint8_t* mv; size_t ml;
        while (!md.atEnd()) {
          if (!md.read(mt, mv, ml)) return false;
          if (mt == tlv::FreshnessPeriod) freshnessMs = (uint32_t)tlv::decodeNni(mv, ml, ok);
        }
        break;
      }
      case tlv::Content: content = cv; contentLen = cl; break;
      case tlv::SignatureInfo: {
        tlv::Decoder sd(cv, cl);
        uint32_t st; const uint8_t* sv; size_t sl;
        while (!sd.atEnd()) {
          if (!sd.read(st, sv, sl)) return false;
          if (st == tlv::SignatureType) sigType = (uint8_t)tlv::decodeNni(sv, sl, ok);
        }
        signedEnd = cv + cl;
        break;
      }
      case tlv::SignatureValue: sigValue = cv; sigLen = cl; break;
      default:
        if (ct <= 31 || (ct & 1)) return false;
    }
    if (!ok) return false;
  }
  if (!haveName) return false;
  if (sigType == 0 && sigValue && sigLen == 32 && signedEnd) {
    uint8_t digest[32];
    Sha256::hash(v, signedEnd - v, digest);
    digestOk = memcmp(digest, sigValue, 32) == 0;
  }
  return true;
}

uint32_t packetType(const uint8_t* wire, size_t len) {
  tlv::Decoder d(wire, len);
  uint32_t t; const uint8_t* v; size_t l;
  return d.read(t, v, l) ? t : 0;
}

// ---------------- LinkFrame ----------------

size_t LinkFrame::encode(uint8_t sender, uint8_t dest, const uint8_t* pkt, size_t pktLen,
                         uint8_t* out, size_t cap) {
  size_t inner = (3 + 1 + 1) * 2 + tlv::varSize(tlv::LpFragment) + tlv::varSize(pktLen) + pktLen;
  tlv::Encoder e(out, cap);
  e.writeHeader(tlv::LpPacket, inner);
  e.writeTlv(tlv::LpSenderId, &sender, 1);
  e.writeTlv(tlv::LpDestId, &dest, 1);
  e.writeTlv(tlv::LpFragment, pkt, pktLen);
  return e.ok() ? e.size() : 0;
}

bool LinkFrame::decode(const uint8_t* wire, size_t len) {
  tlv::Decoder outer(wire, len);
  uint32_t t; const uint8_t* v; size_t l;
  if (!outer.read(t, v, l)) return false;
  sender = 0; dest = FACE_BROADCAST; packet = nullptr; packetLen = 0;
  if (t == tlv::Interest || t == tlv::Data) {  // bare packet (e.g. from a PC tool): unknown sender
    packet = wire; packetLen = len; return true;
  }
  if (t != tlv::LpPacket) return false;
  tlv::Decoder d(v, l);
  uint32_t ft; const uint8_t* fv; size_t fl;
  while (!d.atEnd()) {
    if (!d.read(ft, fv, fl)) return false;
    if (ft == tlv::LpSenderId && fl == 1) sender = fv[0];
    else if (ft == tlv::LpDestId && fl == 1) dest = fv[0];
    else if (ft == tlv::LpFragment) { packet = fv; packetLen = fl; }
  }
  return packet != nullptr;
}

}  // namespace ndn
