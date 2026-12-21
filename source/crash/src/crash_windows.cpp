#ifdef _WIN32
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "crash.h"
#include <windows.h>
#include <io.h>

#include <SDL3/SDL.h>
#include <exception>
#include <map>
#include <psapi.h>
#include <signal.h>
#include <span>
#include <stdio.h>
#include <string>
#include <string_view>
#include <vector>

static constexpr int BACKTRACE_MAX = 256;

namespace
{
	HANDLE log_handle = nullptr;
} // namespace

// ----------------------------------------------------------------------------
// PE parser to retrieve Guid and Age.

struct Guid
{
	uint32_t data1;
	uint16_t data2;
	uint16_t data3;
	uint8_t data4[8];
};

#pragma pack(push, 1)

struct DosHeader
{
	uint16_t e_magic;
	uint8_t padding[58];
	uint32_t e_lfanew;
};

struct CoffHeader
{
	uint16_t machine;
	uint16_t number_of_sections;
	uint32_t time_date_stamp;
	uint32_t pointer_to_symbol_table;
	uint32_t number_of_symbols;
	uint16_t size_of_optional_header;
	uint16_t characteristics;
};

struct DataDirectory
{
	uint32_t virtual_address;
	uint32_t size;
};

struct SectionHeader
{
	char name[8];
	uint32_t virtual_size;
	uint32_t virtual_address;
	uint32_t size_of_raw_data;
	uint32_t pointer_to_raw_data;
	uint32_t pointer_to_relocations;
	uint32_t pointer_to_linenumbers;
	uint16_t number_of_relocations;
	uint16_t number_of_linenumbers;
	uint32_t characteristics;
};

struct DebugDirectoryEntry
{
	uint32_t characteristics;
	uint32_t time_date_stamp;
	uint16_t major_version;
	uint16_t minor_version;
	uint32_t type;
	uint32_t size_of_data;
	uint32_t address_of_raw_data;
	uint32_t pointer_to_raw_data;
};

struct RsdsRecord
{
	uint32_t signature; // 'RSDS' = 0x53445352
	Guid guid;
	uint32_t age;
	// followed by null-terminated PDB path
};

#pragma pack(pop)

static constexpr uint16_t DOS_MAGIC = 0x5A4D;        // 'MZ'
static constexpr uint32_t PE_SIGNATURE = 0x00004550; // 'PE\0\0'
static constexpr uint16_t PE32_MAGIC = 0x10B;
static constexpr uint16_t PE32PLUS_MAGIC = 0x20B;
static constexpr uint32_t CODEVIEW_DEBUG_TYPE = 2;
static constexpr uint32_t RSDS_SIGNATURE = 0x53445352;
static constexpr uint32_t NB10_SIGNATURE = 0x3031424E;
static constexpr uint32_t DEBUG_DIRECTORY_INDEX = 6;

struct DebugIdentity
{
	Guid guid;
	uint32_t age;
};

static bool RvaToOffset(uint64_t *out_offset, uint32_t rva, std::span<const SectionHeader> sections, size_t file_size)
{
	for (const SectionHeader &s : sections)
	{
		if (s.virtual_address <= rva && rva < s.virtual_address + s.virtual_size)
		{
			uint32_t delta = rva - s.virtual_address;
			// In file use `pointer_to_raw_data`, in memory use `virtual_address`.
			// uint64_t offset = (uint64_t)s.pointer_to_raw_data + delta;
			uint64_t offset = (uint64_t)s.virtual_address + delta;
			if (offset >= file_size)
			{
				return false;
			}
			*out_offset = offset;
			return true;
		}
	}
	return false;
}

static DebugIdentity ReadGuid(std::span<const uint8_t> file, std::vector<SectionHeader> *sections)
{
	sections->clear();
	if (file.size() < sizeof(DosHeader))
	{
		return {};
	}

	DosHeader dos;
	memcpy(&dos, &file[0], sizeof(DosHeader));
	if (dos.e_magic != DOS_MAGIC)
	{
		return {};
	}

	uint64_t pe_offset = dos.e_lfanew;
	if (pe_offset + 4 > file.size())
	{
		return {};
	}

	uint32_t pe_sig;
	memcpy(&pe_sig, &file[pe_offset], 4);
	if (pe_sig != PE_SIGNATURE)
	{
		return {};
	}

	uint64_t coff_offset = pe_offset + 4;
	if (coff_offset + sizeof(CoffHeader) > file.size())
	{
		return {};
	}

	CoffHeader coff;
	memcpy(&coff, &file[coff_offset], sizeof(CoffHeader));

	uint64_t opt_offset = coff_offset + sizeof(CoffHeader);
	if (opt_offset + 2 > file.size())
	{
		return {};
	}

	uint16_t opt_magic;
	memcpy(&opt_magic, &file[opt_offset], 2);

	uint32_t num_data_dirs;
	uint64_t data_dir_offset;

	if (opt_magic == PE32_MAGIC)
	{
		uint64_t nrva_offset = opt_offset + 92;
		if (nrva_offset + 4 > file.size())
		{
			return {};
		}
		memcpy(&num_data_dirs, &file[nrva_offset], 4);
		data_dir_offset = nrva_offset + 4;
	}
	else if (opt_magic == PE32PLUS_MAGIC)
	{
		uint64_t nrva_offset = opt_offset + 108;
		if (nrva_offset + 4 > file.size())
		{
			return {};
		}
		memcpy(&num_data_dirs, &file[nrva_offset], 4);
		data_dir_offset = nrva_offset + 4;
	}
	else
	{
		return {};
	}

	if (num_data_dirs <= DEBUG_DIRECTORY_INDEX)
	{
		return {};
	}

	uint64_t debug_dd_offset = data_dir_offset + DEBUG_DIRECTORY_INDEX * sizeof(DataDirectory);
	if (debug_dd_offset + sizeof(DataDirectory) > file.size())
	{
		return {};
	}

	DataDirectory debug_dd;
	memcpy(&debug_dd, &file[debug_dd_offset], sizeof(DataDirectory));
	if (debug_dd.virtual_address == 0 || debug_dd.size == 0)
	{
		return {};
	}

	uint64_t section_table_offset = opt_offset + coff.size_of_optional_header;
	if (section_table_offset + (uint64_t)coff.number_of_sections * sizeof(SectionHeader) > file.size())
	{
		return {};
	}

	sections->resize(coff.number_of_sections);
	memcpy(sections->data(), &file[section_table_offset], coff.number_of_sections * sizeof(SectionHeader));

	uint64_t debug_dir_file_offset;
	if (!RvaToOffset(&debug_dir_file_offset, debug_dd.virtual_address, *sections, file.size()))
	{
		return {};
	}

	uint32_t num_entries = debug_dd.size / sizeof(DebugDirectoryEntry);
	if (num_entries == 0)
	{
		return {};
	}

	for (uint32_t i = 0; i < num_entries && i < 64; ++i)
	{
		uint64_t entry_offset = debug_dir_file_offset + i * sizeof(DebugDirectoryEntry);
		if (entry_offset + sizeof(DebugDirectoryEntry) > file.size())
		{
			return {};
		}

		DebugDirectoryEntry entry;
		memcpy(&entry, &file[entry_offset], sizeof(DebugDirectoryEntry));

		if (entry.type != CODEVIEW_DEBUG_TYPE)
		{
			continue;
		}

		// In file use `pointer_to_raw_data`, in memory use `address_of_raw_data`.
		// uint64_t cv_offset = entry.pointer_to_raw_data;
		uint64_t cv_offset = entry.address_of_raw_data;
		if (cv_offset + 4 > file.size())
		{
			return {};
		}

		uint32_t cv_sig;
		memcpy(&cv_sig, &file[cv_offset], 4);
		if (cv_sig == NB10_SIGNATURE)
		{
			return {};
		}

		if (cv_sig != RSDS_SIGNATURE)
		{
			continue;
		}

		if (cv_offset + sizeof(RsdsRecord) > file.size())
		{
			return {};
		}

		RsdsRecord rsds;
		memcpy(&rsds, &file[cv_offset], sizeof(RsdsRecord));
		return {rsds.guid, rsds.age};
	}

	return {};
}

// ----------------------------------------------------------------------------

static void WriteContext(FILE *f, const CONTEXT *c)
{
	fprintf(f, "context: {{{hexdict:\n");
#ifdef _WIN64
	fprintf(f, "RIP: 0x%llx\n", c->Rip);
	fprintf(f, "EFL: 0x%lx\n", c->EFlags);
	fprintf(f, "RAX: 0x%llx\n", c->Rax);
	fprintf(f, "RBX: 0x%llx\n", c->Rbx);
	fprintf(f, "RCX: 0x%llx\n", c->Rcx);
	fprintf(f, "RDX: 0x%llx\n", c->Rdx);
	fprintf(f, "RSI: 0x%llx\n", c->Rsi);
	fprintf(f, "RDI: 0x%llx\n", c->Rdi);
	fprintf(f, "RSP: 0x%llx\n", c->Rsp);
	fprintf(f, "RBP: 0x%llx\n", c->Rbp);
	fprintf(f, " R8: 0x%llx\n", c->R8);
	fprintf(f, " R9: 0x%llx\n", c->R9);
	fprintf(f, "R10: 0x%llx\n", c->R10);
	fprintf(f, "R11: 0x%llx\n", c->R11);
	fprintf(f, "R12: 0x%llx\n", c->R12);
	fprintf(f, "R13: 0x%llx\n", c->R13);
	fprintf(f, "R14: 0x%llx\n", c->R14);
	fprintf(f, "R15: 0x%llx\n", c->R15);
#else
	fprintf(f, "EIP: 0x%lx\n", c->Eip);
	fprintf(f, "EFL: 0x%lx\n", c->EFlags);
	fprintf(f, "EAX: 0x%lx\n", c->Eax);
	fprintf(f, "EBX: 0x%lx\n", c->Ebx);
	fprintf(f, "ECX: 0x%lx\n", c->Ecx);
	fprintf(f, "EDX: 0x%lx\n", c->Edx);
	fprintf(f, "ESI: 0x%lx\n", c->Esi);
	fprintf(f, "EDI: 0x%lx\n", c->Edi);
	fprintf(f, "ESP: 0x%lx\n", c->Esp);
	fprintf(f, "EBP: 0x%lx\n", c->Ebp);
#endif
	fprintf(f, "}}}\n");
}

static void WriteCrashReport(FILE *log, EXCEPTION_POINTERS *info, std::span<void *> trace)
{
	HANDLE process = GetCurrentProcess();
	HMODULE modules[1024];
	DWORD size;
	std::map<uintptr_t, std::string> addr_to_name;
	std::vector<SectionHeader> sections;
	if (EnumProcessModules(process, modules, sizeof(modules), &size))
	{
		fprintf(log, "module map:\n");
		fprintf(log, "{{{reset}}}\n");
		for (size_t i = 0; i < size / sizeof(HMODULE); ++i)
		{
			char name[MAX_PATH];
			MODULEINFO info;
			if (GetModuleFileNameExA(process, modules[i], name, std::size(name)) && GetModuleInformation(process, modules[i], &info, sizeof(MODULEINFO)))
			{
				addr_to_name.insert(std::make_pair<uintptr_t, std::string>((uintptr_t)info.lpBaseOfDll, name));
				DebugIdentity id = ReadGuid({(const uint8_t *)info.lpBaseOfDll, (size_t)info.SizeOfImage}, &sections);

				size_t start = std::string_view(name).rfind('\\');
				fprintf(log, "{{{module:%zu:%s:pe:", i, &name[start + 1]);
				// fprintf(log, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
				fprintf(log, "%08x%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x", id.guid.data1, id.guid.data2, id.guid.data3, id.guid.data4[0], id.guid.data4[1], id.guid.data4[2], id.guid.data4[3], id.guid.data4[4], id.guid.data4[5], id.guid.data4[6], id.guid.data4[7]);
				fprintf(log, ":%d}}}\n", id.age);

				for (const SectionHeader &section : sections)
				{
					if (section.characteristics & (IMAGE_SCN_CNT_CODE | IMAGE_SCN_CNT_INITIALIZED_DATA))
					{
						fprintf(log, "  {{{mmap:0x%llx:0x%x:load:%zu:", (unsigned long long)info.lpBaseOfDll + section.virtual_address, section.virtual_size, i);
						if (section.characteristics & IMAGE_SCN_MEM_READ)
							fprintf(log, "r");
						if (section.characteristics & IMAGE_SCN_MEM_WRITE)
							fprintf(log, "w");
						if (section.characteristics & IMAGE_SCN_MEM_EXECUTE)
							fprintf(log, "x");
						fprintf(log, ":0x%x}}}\n", section.virtual_address);
					}
				}
				if (sections.empty())
				{
					fprintf(log, "  {{{mmap:0x%llx:0x%lx:load:%zu:rwx:0x%lx}}}\n", (unsigned long long)info.lpBaseOfDll, info.SizeOfImage, i, 0L);
				}
			}
		}
	}
	fprintf(log, "\n");

	fprintf(log, "backtrace:\n");
	for (size_t i = 0; i < trace.size(); ++i)
	{
		fprintf(log, "{{{bt:%zu:0x%llx:ra}}}\n", i, (unsigned long long)trace[i]);
	}
	if (trace.size() == BACKTRACE_MAX)
	{
		fprintf(log, "(limit reached)\n");
	}
	fprintf(log, "\n");

	fprintf(log, "backtrace details:\n");
	for (size_t i = 0; i < trace.size(); ++i)
	{
		uintptr_t addr = (uintptr_t)trace[i];
		auto iter = addr_to_name.upper_bound(addr);
		if (iter == addr_to_name.begin())
		{
			fprintf(log, "[0x%llx]\n", (unsigned long long)addr);
		}
		else
		{
			--iter;
			fprintf(log, "%s(+0x%llx) [0x%llx]\n", iter->second.c_str(), (unsigned long long)(addr - iter->first), (unsigned long long)addr);
		}
	}
	if (trace.size() == BACKTRACE_MAX)
	{
		fprintf(log, "(limit reached)\n");
	}
	fprintf(log, "\n");

	WriteContext(log, info->ContextRecord);
	fprintf(log, "\n");

	EXCEPTION_RECORD *record = info->ExceptionRecord;
	while (record)
	{
		fprintf(log, "exception: 0x%lx\n", record->ExceptionCode);
		fprintf(log, "flags: 0x%lx\n", record->ExceptionFlags);
		fprintf(log, "address: {{{pc:0x%llx:pc}}}\n", (unsigned long long)record->ExceptionAddress);
		for (size_t i = 0; i < record->NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i)
		{
			fprintf(log, "param %zu: 0x%llx\n", i, (unsigned long long)record->ExceptionInformation[i]);
		}
		fprintf(log, "\n");
		record = record->ExceptionRecord;
	}
}

static long
#ifndef _WIN64
__stdcall
#endif
ExceptionHandler(EXCEPTION_POINTERS *info)
{
	fflush(stdout);
	fflush(stderr);

	// Capture backtrace.
	void *trace_buf[BACKTRACE_MAX];
	size_t frames = CaptureStackBackTrace(0, std::size(trace_buf), trace_buf, nullptr);
	std::span<void *> trace = {trace_buf, frames};

	// Write report to stderr, then crash.log, then error.log.
	fprintf(stderr, "\n");
	WriteCrashReport(stderr, info, trace);
	fflush(stderr);

	if (FILE *log = fopen("crash.log", "wb"))
	{
		fprintf(stderr, "writing to crash.log\n");
		WriteCrashReport(log, info, trace);
		fclose(log);
	}

	if (log_handle)
	{
		int fd = _open_osfhandle((intptr_t)log_handle, 0);
		if (fd >= 0)
		{
			FILE *log = _fdopen(fd, "ab");
			if (log)
			{
				fprintf(stderr, "writing to error.log\n");
				fprintf(log, "\n");
				WriteCrashReport(log, info, trace);
				fclose(log);
			}
		}
	}

	fflush(stderr);
	return EXCEPTION_CONTINUE_SEARCH;
}

// ----------------------------------------------------------------------------

static constexpr DWORD EXC_SIGNAL_ABORT = 10001;
static constexpr DWORD EXC_TERMINATE = 10002;
static constexpr DWORD EXC_PURE_CALL = 10003;

static void __cdecl OnAbort(int code)
{
	(void)code;

	// Reinstall in case another thread also aborts, or similar.
	signal(SIGABRT, OnAbort);
	RaiseException(EXC_SIGNAL_ABORT, 0, 0, 0);
}

static void OnTerminate()
{
	RaiseException(EXC_TERMINATE, 0, 0, 0);
}

// Override CRT _purecall to use SEH.
int __cdecl _purecall()
{
	RaiseException(EXC_PURE_CALL, 0, 0, 0);
	return 0;
}

void Crash_Init(const char *argv0, SDL_IOStream *log_file)
{
	(void)argv0;

	// Connect to log file.
	log_handle = SDL_GetPointerProperty(SDL_GetIOProperties(log_file), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, nullptr);

	// Catch SEH exceptions.
	SetUnhandledExceptionFilter(ExceptionHandler);
	// Turn other errors into SEH exceptions.
	signal(SIGABRT, OnAbort);
	std::set_terminate(OnTerminate);
}

void Crash_Update()
{
}

#endif
