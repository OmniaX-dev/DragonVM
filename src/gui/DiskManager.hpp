#pragma once

#include <ogfx/gui/Window.hpp>
#include <ogfx/gui/Widgets.hpp>
#include "../storage/PartitionTable.hpp"
#include "ToolHost.hpp"
#include "DiskWidgets.hpp"
#include "PartitionManager.hpp"

namespace dragon
{
	// ============================================================================
	// DiskDocument — a disk open in the Disk Manager: one of the machine's drives
	// or an image file. The whole disk is copied in a buffer, which the editors
	// change (the changed bytes are tracked); save() writes the changed bytes to
	// the disk.
	//
	// A machine drive is read and written through the drive (the machine sees the
	// writes, the debugger's history journals them). The machine can write to it
	// meanwhile, and another program to a file: sync() re-reads the bytes that
	// weren't changed here.
	// ============================================================================
	class DiskDocument
	{
		public:
			static std::unique_ptr<DiskDocument> openDrive(i32 driveID, hw::VirtualHardDrive& drive, const String& path, String& outError);
			static std::unique_ptr<DiskDocument> openFile(const String& path, String& outError);

			// Re-reads the whole disk (the changes are lost).
			bool reload(String& outError);
			// Re-reads the bytes not changed here, if the drive or the file was written since.
			// Returns whether the buffer changed.
			bool sync(void);
			bool save(String& outError);
			// Writes a range of the buffer to the disk now (and forgets its changes).
			bool saveRange(u64 address, u64 size, String& outError);
			void markChanged(u64 address, u64 size);
			// Asked before every write to the disk: why it can't be written now, or "".
			inline void setLockedFunction(std::function<String(void)> function) { m_whyLocked = std::move(function); }

			inline bool isMachineDrive(void) const { return m_driveID >= 0; }
			inline i32 getDriveID(void) const { return m_driveID; }
			inline const String& getPath(void) const { return m_path; }
			String getName(void) const;
			inline u64 getSize(void) const { return m_buffer.size(); }
			inline stdvec<u8>& getBuffer(void) { return m_buffer; }
			inline u64 getChangedCount(void) const { return m_changedCount; }
			inline bool isChanged(u64 address) const { return address < m_changed.size() && m_changed[address]; }
			// The disk itself.
			inline storage::Disk& getDisk(void) { return *m_disk; }
			// The buffer as a disk: writes to it are marked as changes.
			inline storage::MemoryDisk& getBufferDisk(void) { return *m_bufferDisk; }

		private:
			DiskDocument(void) = default;
			void init_buffer_disk(void);
			void clear_changes(u64 from, u64 to);
			// Files: when it was last written.
			i64 file_time(void) const;

		private:
			i32 m_driveID { -1 };
			hw::VirtualHardDrive* m_drive { nullptr };
			String m_path { "" };
			std::unique_ptr<storage::Disk> m_disk;
			std::unique_ptr<storage::MemoryDisk> m_bufferDisk;
			stdvec<u8> m_buffer;
			std::vector<bool> m_changed;
			u64 m_changedCount { 0 };
			u64 m_changedMin { 0 };
			u64 m_changedMax { 0 };		// exclusive
			u64 m_seenWriteCount { 0 };
			i64 m_seenFileTime { 0 };
			std::function<String(void)> m_whyLocked { nullptr };
	};

	// ============================================================================
	// DiskManagerWindow — the machine's disks and other disk images.
	//
	// The combo box lists the machine's drives and the image files opened here
	// (Open / New); the hex editor edits the selected disk's copy (the reserved
	// areas and the partitions highlighted), Save writes the changed bytes to the
	// disk (for a machine drive: an edit in the history, so it can be undone),
	// Reload drops the changes. "Load binary" copies a file into the copy at the
	// address (saved with Save). "Partitions" opens the partition editor.
	// ============================================================================
	class DiskManagerWindow : public ogfx::gui::SubWindow
	{
		public:
			DiskManagerWindow(ogfx::gui::Window& window, ToolHost& host);
			void build(void);
			// Once the machine is loaded: lists its drives.
			void start(void);
			// Opens an image file (or shows it, if it's open already).
			bool openImage(const String& path);
			// Forgets an image file: it's about to be deleted or moved.
			void closeImage(const String& path);
			// While open: follows the writes of others (the machine) to the shown disk.
			void syncWithMachine(void);
			inline ToolHost& getHost(void) { return m_host; }
			inline DiskDocument* getDocument(void) { return current(); }
			// Opens the Partition Manager for the current disk.
			void openPartitionManager(void);
			// After a tool (partition editor, format, DFS browser) wrote to the document's
			// disk: an edit in the history (machine drives), the view refreshed. what goes
			// to the status line (when not empty).
			void diskWritten(DiskDocument& document, const String& what);

		private:
			void add_machine_drives(void);
			void update_combo(void);
			void select(i32 index);
			void show_document(bool keepView);
			void update_info(void);
			void open_file(void);
			void add_document(std::unique_ptr<DiskDocument> document);
			void new_disk(void);
			void close_file(void);
			void save(void);
			void reload(void);
			void load_binary(void);
			void set_status(const String& text, const Color& color);
			DiskDocument* current(void);

		private:
			ToolHost& m_host;
			stdvec<std::unique_ptr<DiskDocument>> m_documents;
			i32 m_current { -1 };
			bool m_built { false };

			ToolCombo m_diskCombo { getWindow() };
			ToolButton m_openButton { getWindow() };
			ToolButton m_closeButton { getWindow() };
			ogfx::gui::Label m_newSizeTitle { getWindow() };
			FieldInput m_newSizeInput { getWindow() };
			ToolButton m_newButton { getWindow() };
			ToolButton m_saveButton { getWindow() };
			ToolButton m_reloadButton { getWindow() };
			ogfx::gui::Label m_loadAddressTitle { getWindow() };
			FieldInput m_loadAddressInput { getWindow() };
			ToolButton m_loadButton { getWindow() };
			ToolButton m_partitionsButton { getWindow() };
			MessageLine m_infoLine { getWindow() };
			MessageLine m_statusLine { getWindow() };
			ogfx::gui::HexEditor m_hex { getWindow() };
			PartitionManagerWindow m_partitionManager;
	};
}
