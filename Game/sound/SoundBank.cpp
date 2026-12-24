#include "SoundBank.h"
#include "PlaceholderTones.h"
#include "../system/Logger.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace Sound {

	const char* BusName(Bus bus)
	{
		switch (bus) {
		case Bus::Sfx: return "sfx";
		case Bus::Ui: return "ui";
		case Bus::Bgm: return "bgm";
		default: return "?";
		}
	}

	namespace {
		std::string Trim(const std::string& s)
		{
			const char* ws = " \t\r\n";
			const size_t b = s.find_first_not_of(ws);
			if (b == std::string::npos) return std::string();
			return s.substr(b, s.find_last_not_of(ws) - b + 1);
		}

		std::vector<std::string> SplitCsv(const std::string& line)
		{
			std::vector<std::string> out;
			std::string cell;
			std::istringstream iss(line);
			while (std::getline(iss, cell, ',')) out.push_back(Trim(cell));
			if (!line.empty() && line.back() == ',') out.push_back(std::string());
			return out;
		}

		bool ReadFileBytes(const std::string& path, std::vector<uint8_t>& out)
		{
			// 大きさを先に調べて1回で読む(2026-12-09。メニューの BGM(約31MB)を1バイトずつ読むと、Debug ビルドで起動が数秒延びたため)。
			std::ifstream ifs(path, std::ios::binary | std::ios::ate);
			if (!ifs) return false;
			const std::streamoff size = ifs.tellg();
			if (size <= 0) return false;
			out.resize(static_cast<size_t>(size));
			ifs.seekg(0, std::ios::beg);
			ifs.read(reinterpret_cast<char*>(out.data()), size);
			return ifs.gcount() == size;
		}

		// ステレオをモノにする(左右の平均)。3Dの音は位置で左右を決めるので、モノの波形が要る。
		PcmData DownmixToMono(const PcmData& in)
		{
			if (in.channels != 2) return in;
			PcmData out;
			out.sampleRate = in.sampleRate;
			out.channels = 1;
			const uint32_t frames = in.Frames();
			out.samples.resize(frames);
			for (uint32_t i = 0; i < frames; ++i) {
				out.samples[i] = static_cast<int16_t>((static_cast<int>(in.samples[i * 2]) + static_cast<int>(in.samples[i * 2 + 1])) / 2);
			}
			return out;
		}
	}

	SoundBank::LoadReport SoundBank::Load(const std::string& catalogPath, const std::string& soundDirectory, const IAudioDecoder& decoder, IAudioBackend& backend)
	{
		m_sounds.clear();
		m_groups.clear();
		m_report = LoadReport{};

		std::ifstream ifs(catalogPath, std::ios::binary);
		if (!ifs) {
			m_report.catalogMissing = true;
			LOG_WARN("Sound", "sound catalog not found: %s (no sounds are available)", catalogPath.c_str());
			return m_report;
		}

		std::map<std::string, int> column;	// 見出し名 → 列の番号
		bool haveHeader = false;
		std::string line;
		int lineNo = 0;
		while (std::getline(ifs, line)) {
			++lineNo;
			if (lineNo == 1 && line.size() >= 3 && static_cast<uint8_t>(line[0]) == 0xEF && static_cast<uint8_t>(line[1]) == 0xBB && static_cast<uint8_t>(line[2]) == 0xBF) {
				line = line.substr(3);	// BOM
			}
			line = Trim(line);
			if (line.empty() || line[0] == '#') continue;
			const std::vector<std::string> cells = SplitCsv(line);
			if (!haveHeader) {
				for (size_t i = 0; i < cells.size(); ++i) column[cells[i]] = static_cast<int>(i);
				haveHeader = true;
				if (!column.count("name")) {
					LOG_WARN("Sound", "sound catalog %s: header has no 'name' column; ignoring the catalog", catalogPath.c_str());
					return m_report;
				}
				continue;
			}

			auto cell = [&](const char* key) -> std::string {
				auto it = column.find(key);
				if (it == column.end() || it->second >= static_cast<int>(cells.size())) return std::string();
				return cells[it->second];
			};
			auto number = [&](const char* key, float def) -> float {
				const std::string t = cell(key);
				return t.empty() ? def : static_cast<float>(std::atof(t.c_str()));
			};
			auto flag = [&](const char* key, bool def) -> bool {
				const std::string t = cell(key);
				return t.empty() ? def : (t == "1" || t == "true");
			};

			SoundDef d;
			d.name = cell("name");
			if (d.name.empty()) continue;
			if (Find(d.name) != kInvalidSound) {
				LOG_WARN("Sound", "sound catalog line %d: duplicate name '%s' ignored", lineNo, d.name.c_str());
				continue;
			}
			d.file = cell("file");
			const std::string bus = cell("bus");
			if (bus == "ui") d.bus = Bus::Ui;
			else if (bus == "bgm") d.bus = Bus::Bgm;
			else {
				if (!bus.empty() && bus != "sfx") LOG_WARN("Sound", "sound '%s': unknown bus '%s' (using sfx)", d.name.c_str(), bus.c_str());
				d.bus = Bus::Sfx;
			}
			d.volume = std::max(0.0f, number("volume", 1.0f));
			d.csvVolume = d.volume;
			d.group = cell("group");
			d.pitchJitter = std::clamp(number("pitch_jitter", 0.0f), 0.0f, 0.5f);
			d.volumeJitter = std::clamp(number("volume_jitter", 0.0f), 0.0f, 0.9f);
			d.loop = flag("loop", false);
			d.spatial = flag("spatial", false);
			d.priority = static_cast<int>(number("priority", 5.0f));
			d.maxVoices = std::max(1, static_cast<int>(number("max_voices", 4.0f)));
			d.minIntervalSeconds = std::max(0.0f, number("min_interval", 0.0f));
			d.minDistance = std::max(0.0f, number("min_distance", 3.0f));
			d.maxDistance = std::max(d.minDistance + 0.1f, number("max_distance", 60.0f));
			const std::string shapeText = cell("ph_shape");
			if (!shapeText.empty()) {
				bool ok = false;
				d.phShape = ParsePlaceholderShape(shapeText, &ok);
				if (!ok) LOG_WARN("Sound", "sound '%s': unknown ph_shape '%s' (using sine)", d.name.c_str(), shapeText.c_str());
			}
			d.phFreq = number("ph_freq", 440.0f);
			d.phSeconds = number("ph_seconds", 0.2f);

			// 波形: ファイル → だめなら仮の音。
			PcmData pcm;
			bool haveFile = false;
			if (!d.file.empty()) {
				std::vector<uint8_t> bytes;
				const std::string path = soundDirectory + d.file;
				if (!ReadFileBytes(path, bytes)) {
					LOG_WARN("Sound", "sound '%s': file not found (%s); using a placeholder tone", d.name.c_str(), path.c_str());
				} else {
					std::string error;
					if (!decoder.Decode(bytes, pcm, error)) {
						LOG_WARN("Sound", "sound '%s': cannot decode %s (%s); using a placeholder tone", d.name.c_str(), path.c_str(), error.c_str());
					} else {
						haveFile = true;
					}
				}
			}
			if (!haveFile) {
				pcm = GeneratePlaceholderTone(d.phShape, d.phFreq, d.phSeconds, d.loop);
				d.placeholder = true;
				++m_report.placeholders;
			} else {
				++m_report.fromFile;
			}
			if (d.spatial && pcm.channels == 2) {
				LOG_WARN("Sound", "sound '%s': stereo file used as a 3D sound; mixed down to mono", d.name.c_str());
				pcm = DownmixToMono(pcm);
			}

			d.channels = pcm.channels;
			d.sampleRate = pcm.sampleRate;
			d.durationSeconds = pcm.sampleRate ? static_cast<float>(pcm.Frames()) / static_cast<float>(pcm.sampleRate) : 0.0f;
			d.buffer = backend.CreateBuffer(pcm);
			if (d.buffer == kInvalidHandle) {
				d.loadFailed = true;
				++m_report.failed;
				LOG_WARN("Sound", "sound '%s': the backend could not take the waveform; this sound will not play", d.name.c_str());
			}
			m_sounds.push_back(std::move(d));
		}
		m_report.total = static_cast<int>(m_sounds.size());

		// 変化版の組(group列)。組の名前が音の名前と重なると、どちらを指すか決まらないので警告して組を使わない。
		for (size_t i = 0; i < m_sounds.size(); ++i) {
			const std::string& g = m_sounds[i].group;
			if (g.empty()) continue;
			if (Find(g) != kInvalidSound) {
				LOG_WARN("Sound", "sound '%s': group name '%s' is also a sound name; the group is ignored", m_sounds[i].name.c_str(), g.c_str());
				continue;
			}
			m_groups[g].push_back(static_cast<SoundId>(i));
		}
		LOG_INFO("Sound", "sound catalog loaded: %d sounds (%d from files, %d placeholder tones, %d failed)", m_report.total, m_report.fromFile, m_report.placeholders, m_report.failed);
		return m_report;
	}

	SoundId SoundBank::Find(const std::string& name) const
	{
		for (size_t i = 0; i < m_sounds.size(); ++i) {
			if (m_sounds[i].name == name) return static_cast<SoundId>(i);
		}
		return kInvalidSound;
	}

	const SoundDef* SoundBank::Get(SoundId id) const
	{
		if (id < 0 || id >= static_cast<int>(m_sounds.size())) return nullptr;
		return &m_sounds[id];
	}

	const std::vector<SoundId>* SoundBank::FindGroup(const std::string& name) const
	{
		auto it = m_groups.find(name);
		return it == m_groups.end() ? nullptr : &it->second;
	}

	void SoundBank::SetVolume(SoundId id, float volume)
	{
		if (id < 0 || id >= static_cast<int>(m_sounds.size())) return;
		m_sounds[id].volume = std::max(0.0f, volume);
	}

	SoundId SoundBank::AddGenerated(const SoundDef& def, const PcmData& pcm, IAudioBackend& backend)
	{
		if (def.name.empty() || Find(def.name) != kInvalidSound) return kInvalidSound;
		SoundDef d = def;
		d.csvVolume = d.volume;
		d.placeholder = false;
		d.channels = pcm.channels;
		d.sampleRate = pcm.sampleRate;
		d.durationSeconds = pcm.sampleRate ? static_cast<float>(pcm.Frames()) / static_cast<float>(pcm.sampleRate) : 0.0f;
		d.buffer = backend.CreateBuffer(pcm);
		if (d.buffer == kInvalidHandle) {
			LOG_WARN("Sound", "generated sound '%s': the backend could not take the waveform", d.name.c_str());
			return kInvalidSound;
		}
		m_sounds.push_back(std::move(d));
		return static_cast<SoundId>(m_sounds.size() - 1);
	}

	bool SoundBank::ReplaceWaveform(SoundId id, const PcmData& pcm, IAudioBackend& backend)
	{
		if (id < 0 || id >= static_cast<int>(m_sounds.size())) return false;
		const BufferHandle buffer = backend.CreateBuffer(pcm);
		if (buffer == kInvalidHandle) return false;
		SoundDef& d = m_sounds[id];
		d.buffer = buffer;
		d.channels = pcm.channels;
		d.sampleRate = pcm.sampleRate;
		d.durationSeconds = pcm.sampleRate ? static_cast<float>(pcm.Frames()) / static_cast<float>(pcm.sampleRate) : 0.0f;
		return true;
	}

} // namespace Sound
