#include "replay_buffer.h"
#include "core/i18n.h"
#include <algorithm>
#include <utility>
#include <cstring>
#include <stdexcept>

namespace clipsapp {
void PacketFile::copyTo(void* destination, qint64 offset, int size) const {
    const auto bytes = read(offset, size);
    if (bytes.size() != size) throw std::runtime_error(trText("Paquet incomplet dans le replay.").toStdString());
    std::memcpy(destination, bytes.constData(), size_t(size));
}
void EncodedPacket::copyTo(void* destination) const {
    if (file) file->copyTo(destination, offset, size);
    else std::memcpy(destination, data.constData(), size_t(data.size()));
}
class VideoPages::Page final : public PacketFile {
public:
    static constexpr int capacity = 1024 * 1024;
    std::unique_ptr<char[]> storage{new char[capacity]};
    const char* at(qint64 offset, int length) const {
        if (length < 0 || offset < 0 || offset > capacity - length) throw std::out_of_range(trText("Paquet hors du tampon.").toStdString());
        return storage.get() + offset;
    }
    QByteArray read(qint64 offset, int length) const override { return QByteArray(at(offset,length), length); }
    void copyTo(void* destination, qint64 offset, int length) const override {
        std::memcpy(destination, at(offset,length), size_t(length));
    }
};
// A packet spanning the page boundary keeps only the two ranges it needs.
// Never link pages to each other: an old export must not pin future pages.
class VideoPages::Split final : public PacketFile {
public:
    Split(std::shared_ptr<Page> first, std::shared_ptr<Page> next)
        : a(std::move(first)), b(std::move(next)) {}
    QByteArray read(qint64 offset, int length) const override {
        QByteArray result(length, Qt::Uninitialized);
        copyTo(result.data(),offset,length);
        return result;
    }
    void copyTo(void* dest, qint64 offset, int length) const override {
        if (offset < 0 || offset >= Page::capacity || length <= Page::capacity - offset || length > Page::capacity)
            throw std::out_of_range(trText("Limites de paquet invalides.").toStdString());
        const auto first = int(Page::capacity - offset);
        a->copyTo(dest,offset,first);
        b->copyTo(static_cast<char*>(dest) + first,0,length - first);
    }
private:
    std::shared_ptr<const Page> a, b;
};
void VideoPages::store(EncodedPacket& packet, const char* data, int length) {
    if (!data || length <= 0) throw std::invalid_argument(trText("Paquet vidéo vide.").toStdString());
    packet.file.reset(); packet.data.clear(); packet.offset = 0; packet.size = 0;
    // An entire packet up to one page spans at most two ranges. Keep larger
    // keyframes separate so they cannot pin chains of old pages.
    if (length > Page::capacity) {
        packet.data = QByteArray(data,length);
        return;
    }
    if (!m_page || m_used == Page::capacity) {
        m_page = std::make_shared<Page>();
        m_used = 0;
    }
    const int first = std::min(length,Page::capacity - m_used);
    std::memcpy(m_page->storage.get() + m_used, data, size_t(first));
    packet.offset = m_used; packet.size = length;
    if (first == length) {
        packet.file = m_page; m_used += length;
    } else {
        auto next = std::make_shared<Page>();
        packet.file = std::make_shared<Split>(m_page,next);
        m_page = std::move(next); m_used = length-first;
        std::memcpy(m_page->storage.get(),data+first,size_t(m_used));
    }
}
ReplayBuffer::ReplayBuffer(qint64 durationUs, qint64 limitBytes)
    : m_duration(durationUs), m_limit(limitBytes) {}
void ReplayBuffer::clear() { m_blocks.clear(); m_keys.clear(); m_bytes = 0; m_latestVideo = -1; }
void ReplayBuffer::discardBefore(qint64 timeUs) {
    // Streams can arrive out of order. Entire expired blocks can go at once.
    for (auto it = m_blocks.begin(); it != m_blocks.end();) {
        if (it->last < timeUs) { m_bytes -= it->bytes; it = m_blocks.erase(it); continue; }
        if (it->first < timeUs) {
            it->packets.removeIf([&](const EncodedPacket& packet) {
                if (packet.dtsUs >= timeUs) return false;
                const auto bytes = packet.storageBytes();
                it->bytes -= bytes; m_bytes -= bytes; return true;
            });
            it->first = timeUs;
        }
        ++it;
    }
}
void ReplayBuffer::push(EncodedPacket packet) {
    if (!m_keys.empty() && packet.dtsUs < m_keys.front().dts) return;
    if (packet.stream == 0 && packet.keyframe) m_keys.push_back({packet.dtsUs, packet.ptsUs});
    if (packet.stream == 0) m_latestVideo = std::max(m_latestVideo, packet.ptsUs + packet.durationUs);
    if (m_blocks.empty() || m_blocks.back().packets.size() >= 256) m_blocks.emplace_back();
    auto& block = m_blocks.back();
    block.first = std::min(block.first, packet.dtsUs);
    block.last = std::max(block.last, std::max(packet.dtsUs, packet.ptsUs));
    const auto bytes = packet.storageBytes();
    m_bytes += bytes; block.bytes += bytes; block.packets.append(std::move(packet));
    while (m_keys.size() >= 2 && m_keys[1].pts <= m_latestVideo - m_duration) {
        m_keys.pop_front(); discardBefore(m_keys.front().dts);
    }
    while (m_bytes > m_limit && !m_blocks.empty()) {
        if (m_keys.size() < 2) { clear(); break; }
        m_keys.pop_front(); discardBefore(m_keys.front().dts);
    }
}
QList<EncodedPacket> ReplayBuffer::fromLastKeyframe() const {
    if (m_keys.empty()) return {};
    const auto key = m_keys.back(); QList<EncodedPacket> result;
    for (const auto& block : m_blocks) {
        if (block.last < key.dts) continue;
        for (const auto& packet : block.packets)
            if (packet.stream == 0 ? packet.dtsUs >= key.dts : packet.ptsUs >= key.pts) result.append(packet);
    }
    // At the same instant, the picture comes first: the recording starts on it.
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return std::make_pair(a.dtsUs, a.stream != 0) < std::make_pair(b.dtsUs, b.stream != 0); });
    return result;
}
ReplaySnapshot ReplayBuffer::snapshot() const {
    ReplaySnapshot result;
    if (m_keys.empty()) return result;
    const auto key = m_keys.front();
    const auto decodingOrder = [](const auto& a, const auto& b) { return a.dtsUs < b.dtsUs; };
    QList<EncodedPacket> video;
    for (const auto& block : m_blocks) for (const auto& packet : block.packets) if (packet.stream == 0 && packet.dtsUs >= key.dts) video.append(packet);
    if (!std::is_sorted(video.cbegin(), video.cend(), decodingOrder)) std::stable_sort(video.begin(), video.end(), decodingOrder);
    // A B-frame is decoded after the picture that follows it on screen. Such a stream may only
    // stop where the next picture decoded is also the next one shown: cut anywhere else, the clip
    // would end on a hole. The few pictures past that point are still being reordered.
    qsizetype count = video.size();
    if (std::any_of(video.cbegin(), video.cend(), [](const auto& packet) { return packet.ptsUs != packet.dtsUs; })) {
        count = 0; qint64 latest = video.first().ptsUs;
        for (qsizetype index = 0; index + 1 < video.size(); ++index) {
            latest = std::max(latest, video[index].ptsUs);
            if (video[index + 1].ptsUs > latest) count = index + 1;
        }
    }
    if (!count) return result;
    // Time starts where the first picture is shown, which reordering puts after where it is decoded.
    result.startUs = key.pts; result.packets = video.first(count);
    for (const auto& packet : result.packets) result.endUs = std::max(result.endUs, packet.ptsUs + packet.durationUs);
    for (const auto& block : m_blocks) for (const auto& packet : block.packets)
        if (packet.stream != 0 && packet.ptsUs >= result.startUs && packet.ptsUs < result.endUs) result.packets.append(packet);
    std::stable_sort(result.packets.begin(), result.packets.end(), decodingOrder);
    return result;
}
}
