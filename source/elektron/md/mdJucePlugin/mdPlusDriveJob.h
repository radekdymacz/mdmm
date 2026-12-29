#pragma once

#include "mdLib/mddevice.h"
#include "mdLib/mdplusdriveslots.h"

#include "synthLib/plugin.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace mdJucePlugin
{
	// What happens to the +Drive, or to the machine's memory from it
	struct PlusDriveChange
	{
		enum class Kind : uint8_t
		{
			Create,		// an empty drive; the firmware formats it
			Install,	// the drive of a file (image)
			Remove,
			Refresh,	// the same drive: the firmware is to read it again
			Load,		// snapshot slot
			LoadBank	// sample bank slot
		};
		Kind kind = Kind::Refresh;
		md::PlusDriveImage image;
		uint32_t slot = 0;
		std::string done;		// said when it is
	};

	// How the last job went
	struct PlusDriveOutcome
	{
		bool ok = true;
		std::string text;
		bool memoryReplaced = false;	// the documents are to be read again
	};

	// The drive as the page shows it
	struct PlusDriveView
	{
		bool present = false;
		uint64_t bytes = 0;
		bool busy = false;				// a change is being made
		bool waitingForStop = false;	// it is ready, and the sequencer plays
		bool formatted = false;			// laid out as this editor knows it: the lists are read
		std::vector<md::PlusDriveSlot> snapshots, banks;
		uint8_t snapshot = 0xff;		// the snapshot the machine works on, its sample bank
		uint8_t bank = 0xff;
		uint64_t deviceId = 0, epoch = 0, generation = 0;	// the drive the lists were read from
	};

	// A change to one slot, made by the editor on the drive while the machine runs
	struct PlusDriveEdit
	{
		enum class Do : uint8_t { Save, Rename, Lock, Unlock, Copy, Clear };
		Do what = Do::Save;
		md::PlusDriveList list = md::PlusDriveList::Snapshots;
		uint32_t slot = 0;
		uint32_t to = 0;		// Copy
		std::string name;		// Rename; Save into an empty slot
	};

	// The firmware looks for a +Drive, and formats an empty one, only while it starts. So another machine with the change
	// starts on this thread while the one that plays goes on, and takes its place when its main screen is up and the
	// sequencer stands still: nothing restarts to see or to hear. When the memory changed meanwhile it starts once more
	// from the memory as it is then.
	class PlusDriveJob
	{
	public:
		enum class Phase : uint8_t { Starting, WaitingForStop, Done, Failed };

		PlusDriveJob(synthLib::Plugin& _plugin, PlusDriveChange _change);
		~PlusDriveJob();	// stops it, nothing is changed then
		PlusDriveJob(const PlusDriveJob&) = delete;
		PlusDriveJob& operator=(const PlusDriveJob&) = delete;

		Phase phase() const { return m_phase.load(std::memory_order_acquire); }
		PlusDriveChange::Kind kind() const { return m_kind; }
		const std::string& done() const { return m_done; }			// what to say once it is Done
		const std::string& error() const { return m_error; }		// once it Failed

	private:
		enum class Attempt : uint8_t { Again, Finished };
		void run();
		Attempt attempt();
		Attempt fail(std::string _error);
		bool applyTo(md::DeviceStateCapture& _capture, std::string& _error) const;
		bool pause(int _ms) const;	// false: stopped

		synthLib::Plugin& m_plugin;
		const PlusDriveChange::Kind m_kind;
		const std::string m_done;
		PlusDriveChange m_change;		// the thread's
		std::string m_error;
		std::atomic<Phase> m_phase{Phase::Starting};
		std::atomic<bool> m_stop{false};
		md::Device* m_live = nullptr;	// compared under the lock, with its id and epoch
		uint64_t m_deviceId = 0;
		uint64_t m_epoch = 0;
		bool m_formatted = false;
		std::thread m_thread;
	};
}
