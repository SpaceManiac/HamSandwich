#if (defined(linux) || defined(__linux) || defined(__linux__)) && !__ANDROID__
#include "crash.h"
#include <SDL3/SDL.h>
#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <iterator>
#include <link.h>
#include <signal.h>
#include <span>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <string_view>
#include <ucontext.h>
#include <unistd.h>

static constexpr int BACKTRACE_MAX = 256;

typedef ElfW(Phdr) Phdr;
typedef ElfW(Nhdr) Nhdr;

namespace
{
	int log_fd = -1;

	char program_name[256];
	std::string module_map;

	int module_id = -1;
	unsigned long long module_map_seen = 0;
} // namespace

static void string_appendf(std::string *buffer, const char *format, ...)
{
	va_list args, args2;
	va_start(args, format);
	va_copy(args2, args);

	// Try to print to the existing capacity. Maybe we'll get lucky and it'll be enough.
	size_t start = buffer->length();
	buffer->resize(buffer->capacity());
	size_t remaining = buffer->size() - start;
	// NB: snprintf's size argument includes the null terminator, which is redundant
	// with the one that std::string supplies, but writing past std::string's end seems iffy,
	// so just erase the extra '\0' afterwards.
	int desired_without_null = vsnprintf(&(*buffer)[start], remaining, format, args);
	SDL_assert(desired_without_null >= 0);

	if ((size_t)desired_without_null >= remaining)
	{
		// It wasn't enough. Grow the buffer to fit everything and print again.
		buffer->resize(start + desired_without_null + 1);
		desired_without_null = vsnprintf(&(*buffer)[start], buffer->size() - start, format, args2);
		buffer->resize(start + desired_without_null);
	}
	else
	{
		// It was enough. Chop off snprintf's null terminator.
		buffer->resize(start + desired_without_null);
	}

	va_end(args2);
	va_end(args);
}

#define LIT(STR) STR, std::size(STR) - 1

static void WriteInt(int fd, uintptr_t number, int base = 10)
{
	if (number == 0)
	{
		write(fd, LIT("0"));
		return;
	}

	static const char DIGITS[] = "0123456789abcdef";
	char buffer[64] = {};
	size_t i = 0;
	while (number && i < std::size(buffer))
	{
		buffer[i] = DIGITS[number % base];
		number /= base;
		++i;
	}
	while (i)
	{
		--i;
		write(fd, &buffer[i], 1);
	}
}

static void WriteSiginfo(int fd, const siginfo_t *info)
{
	write(fd, LIT("signal: "));
	WriteInt(fd, info->si_signo);
	write(fd, LIT("\nerrno: "));
	WriteInt(fd, info->si_errno);
	write(fd, LIT("\ncode: 0x"));
	WriteInt(fd, info->si_code, 16);
	write(fd, LIT("\n"));

	if (info->si_code == SI_USER)
	{
		write(fd, LIT("pid: "));
		WriteInt(fd, info->si_pid);
		write(fd, LIT("\n"));
		write(fd, LIT("uid: "));
		WriteInt(fd, info->si_uid);
		write(fd, LIT("\n"));
	}

	if (info->si_signo == SIGILL || info->si_signo == SIGFPE || info->si_signo == SIGSEGV || info->si_signo == SIGBUS || info->si_signo == SIGTRAP)
	{
		write(fd, LIT("addr: {{{pc:0x"));
		WriteInt(fd, (uintptr_t)info->si_addr, 16);
		write(fd, LIT(":pc}}}\n"));
	}
}

static void WriteContextItem(int fd, std::string_view name, uintptr_t value)
{
	write(fd, name.data(), name.size());
	write(fd, LIT(": 0x"));
	WriteInt(fd, value, 16);
	write(fd, LIT("\n"));
}

static void WriteContext(int fd, const ucontext_t *context)
{
	write(fd, LIT("context: {{{hexdict:\n"));
	WriteContextItem(fd, "RIP", context->uc_mcontext.gregs[REG_RIP]);
	WriteContextItem(fd, "EFL", context->uc_mcontext.gregs[REG_EFL]);
	WriteContextItem(fd, "RAX", context->uc_mcontext.gregs[REG_RAX]);
	WriteContextItem(fd, "RBX", context->uc_mcontext.gregs[REG_RBX]);
	WriteContextItem(fd, "RCX", context->uc_mcontext.gregs[REG_RCX]);
	WriteContextItem(fd, "RDX", context->uc_mcontext.gregs[REG_RDX]);
	WriteContextItem(fd, "RSI", context->uc_mcontext.gregs[REG_RSI]);
	WriteContextItem(fd, "RDI", context->uc_mcontext.gregs[REG_RDI]);
	WriteContextItem(fd, "RSP", context->uc_mcontext.gregs[REG_RSP]);
	WriteContextItem(fd, "RBP", context->uc_mcontext.gregs[REG_RBP]);
	WriteContextItem(fd, " R8", context->uc_mcontext.gregs[REG_R8]);
	WriteContextItem(fd, " R9", context->uc_mcontext.gregs[REG_R9]);
	WriteContextItem(fd, "R10", context->uc_mcontext.gregs[REG_R10]);
	WriteContextItem(fd, "R11", context->uc_mcontext.gregs[REG_R11]);
	WriteContextItem(fd, "R12", context->uc_mcontext.gregs[REG_R12]);
	WriteContextItem(fd, "R13", context->uc_mcontext.gregs[REG_R13]);
	WriteContextItem(fd, "R14", context->uc_mcontext.gregs[REG_R14]);
	WriteContextItem(fd, "R15", context->uc_mcontext.gregs[REG_R15]);
	write(fd, LIT("}}}\n"));
}

static void WriteCrashReport(int fd, const siginfo_t *info, const ucontext_t *context, std::span<void *> trace)
{
	write(fd, LIT("module map:\n"));
	write(fd, module_map.data(), module_map.size());

	write(fd, LIT("\nbacktrace:\n"));
	for (size_t i = 0; i < trace.size(); ++i)
	{
		write(fd, LIT("{{{bt:"));
		WriteInt(fd, i);
		write(fd, LIT(":0x"));
		WriteInt(fd, (uintptr_t)trace[i], 16);
		write(fd, LIT(":ra}}}\n"));
	}
	if (trace.size() == BACKTRACE_MAX)
	{
		write(fd, LIT("(limit reached)\n"));
	}

	write(fd, LIT("\nbacktrace details:\n"));
	backtrace_symbols_fd(trace.data(), trace.size(), fd);
	if (trace.size() == BACKTRACE_MAX)
	{
		write(fd, LIT("(limit reached)\n"));
	}

	write(fd, LIT("\n"));
	WriteContext(fd, (const ucontext_t *)context);

	write(fd, LIT("\n"));
	WriteSiginfo(fd, info);

	write(fd, LIT("\n"));
}

static void SignalHandler(int signo, siginfo_t *info, void *context)
{
	info->si_signo = signo;
	const ucontext_t *ucontext = (const ucontext_t *)context;

	// Capture backtrace.
	void *trace_buf[BACKTRACE_MAX];
	int frames = backtrace(trace_buf, std::size(trace_buf));
	std::span<void *> trace = {trace_buf, (size_t)frames};

	// Write report to stderr, then crash.log, then error.log.
	write(STDERR_FILENO, LIT("\n"));
	WriteCrashReport(STDERR_FILENO, info, ucontext, trace);

	if (int fd = open("crash.log", O_WRONLY | O_CREAT | O_TRUNC, 0700); fd != -1)
	{
		write(STDERR_FILENO, LIT("writing to crash.log\n"));
		WriteCrashReport(fd, info, ucontext, trace);
		close(fd);
	}

	if (log_fd != -1)
	{
		write(STDERR_FILENO, LIT("writing to error.log\n"));
		write(log_fd, LIT("\n"));
		WriteCrashReport(log_fd, info, ucontext, trace);
	}

	// If we hit SIGSEGV or similar, uninstall the signal handler and re-raise
	// so the outside world sees us as having crashed.
	struct sigaction action = {};
	action.sa_flags = 0;
	action.sa_handler = SIG_DFL;
	sigaction(signo, &action, nullptr);
	raise(signo);
	// Last chance in case SA_NODEFER was forgotten.
	_exit(1);
}

void Crash_Init(const char *argv0, SDL_IOStream *log_file)
{
	SDL_strlcpy(program_name, argv0, std::size(program_name));

	// Connect to log file.
	log_fd = SDL_GetNumberProperty(SDL_GetIOProperties(log_file), SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);

	// Warm up module map.
	Crash_Update();
	// Warm up libgcc, per man page.
	void *trace[1];
	backtrace(trace, std::size(trace));

	// Install signal handler for signals which dump core by default.
	// NB: SDL has SIGINT and SIGTERM handlers already, don't set them here.
	struct sigaction action = {};
	// SA_NODEFER means the signal is not blocked, allowing us to reraise it
	// at the end of the handler.
	action.sa_flags = SA_SIGINFO | SA_NODEFER;
	action.sa_sigaction = SignalHandler;
	sigaction(SIGABRT, &action, nullptr);
	sigaction(SIGBUS, &action, nullptr);
	sigaction(SIGFPE, &action, nullptr);
	sigaction(SIGILL, &action, nullptr);
	// SIGIOT == SIGABRT
	sigaction(SIGQUIT, &action, nullptr);
	sigaction(SIGSEGV, &action, nullptr);
	sigaction(SIGSYS, &action, nullptr);
	sigaction(SIGTRAP, &action, nullptr);
	// SIGUNUSED == SIGSYS
}

static int AlignUp(int x, int y)
{
	if (x % y != 0)
		x = x + y - (x % y);
	return x;
}

static std::span<const uint8_t> GetBuildId(const dl_phdr_info *info)
{
	for (int i = 0; i < info->dlpi_phnum; ++i)
	{
		const Phdr *phdr = &info->dlpi_phdr[i];
		if (phdr->p_type == PT_NOTE)
		{
			const uint8_t *memory = (const uint8_t *)(info->dlpi_addr + phdr->p_vaddr);
			auto note = (const Nhdr *)memory;
			const uint8_t *name = note->n_namesz == 0 ? nullptr : memory + sizeof(*note);
			const uint8_t *desc = note->n_descsz == 0 ? nullptr : memory + sizeof(*note) + AlignUp(note->n_namesz, 4);
			if (note->n_namesz == 4 && !memcmp(name, "GNU", 4) && note->n_type == NT_GNU_BUILD_ID)
			{
				return {desc, note->n_descsz};
			}
		}
	}
	return {};
}

static int PhdrCallback(dl_phdr_info *info, size_t info_size, void *data)
{
	(void)info_size;
	(void)data;

	++module_id;
	if (module_id == 0)
	{
		if (info->dlpi_adds == module_map_seen)
		{
			return 1;
		}
		module_map_seen = info->dlpi_adds;
		module_map = "{{{reset}}}\n";
	}

	auto buildid = GetBuildId(info);
	const char *name = module_id == 0 ? program_name : info->dlpi_name;
	size_t start = std::string_view(name).rfind('/');
	string_appendf(&module_map, "{{{module:%d:%s:elf:", module_id, name + (start + 1));
	if (!buildid.empty())
	{
		for (int x : buildid)
		{
			string_appendf(&module_map, "%02x", x);
		}
	}
	else
	{
		string_appendf(&module_map, "0");
	}
	string_appendf(&module_map, "}}}\n");

	for (int i = 0; i < info->dlpi_phnum; ++i)
	{
		const Phdr *phdr = &info->dlpi_phdr[i];
		if (phdr->p_type == PT_LOAD)
		{
			// mmap:0xSTART:0xSIZE:load:MODULE_ID:rwx:P_VADDR
			string_appendf(&module_map, "  {{{mmap:0x%lx:0x%lx:load:%d:", info->dlpi_addr + phdr->p_vaddr, phdr->p_memsz, module_id);
			if (phdr->p_flags & PF_R)
				string_appendf(&module_map, "r");
			if (phdr->p_flags & PF_W)
				string_appendf(&module_map, "w");
			if (phdr->p_flags & PF_X)
				string_appendf(&module_map, "x");
			string_appendf(&module_map, ":0x%lx}}}\n", phdr->p_vaddr);
		}
	}
	return 0;
}

void Crash_Update()
{
	module_id = -1;
	dl_iterate_phdr(PhdrCallback, nullptr);
}

#endif
