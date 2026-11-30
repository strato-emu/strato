// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <vector>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include "IClient.h"

namespace skyline::service::socket {
    namespace {
        /**
         * @brief IPv4 socket address in the Horizon BSD ABI
         */
        struct BsdSockAddrIn {
            u8 length; //!< Address size in bytes
            u8 family; //!< Guest address family
            u16 port; //!< Port in network byte order
            u32 address; //!< IPv4 address in network byte order
            u8 padding[8]; //!< Reserved bytes
        };
        static_assert(sizeof(BsdSockAddrIn) == 0x10);

        /**
         * @brief Translates the supported Horizon message flags to Linux
         * @param flags The guest message flags
         * @return Host flags, or -1 when no equivalent has been established
         */
        i32 GetMessageFlags(u32 flags) {
            constexpr u32 SupportedFlags{0x1 | 0x2 | 0x4 | 0x8 | 0x40 | 0x80 | 0x20000};
            if (flags & ~SupportedFlags)
                return -1;

            i32 hostFlags{};
            if (flags & 0x1)
                hostFlags |= MSG_OOB;
            if (flags & 0x2)
                hostFlags |= MSG_PEEK;
            if (flags & 0x4)
                hostFlags |= MSG_DONTROUTE;
            if (flags & 0x8)
                hostFlags |= MSG_EOR;
            if (flags & 0x40)
                hostFlags |= MSG_WAITALL;
            if (flags & 0x80)
                hostFlags |= MSG_DONTWAIT;
            if (flags & 0x20000)
                hostFlags |= MSG_NOSIGNAL;
            return hostFlags;
        }

        /**
         * @brief Converts a guest IPv4 address without changing its network byte order
         * @param buffer The guest address bytes
         * @param address The converted host address
         * @return Zero on success or a Linux error code
         */
        i32 ReadAddress(const span<u8> &buffer, sockaddr_in &address) {
            if (buffer.size() < sizeof(BsdSockAddrIn))
                return EINVAL;

            BsdSockAddrIn guest{};
            std::memcpy(&guest, buffer.data(), sizeof(guest));
            if (guest.family != AF_INET)
                return EAFNOSUPPORT;

            address.sin_family = AF_INET;
            address.sin_port = guest.port;
            address.sin_addr.s_addr = guest.address;
            return 0;
        }

        /**
         * @brief Copies a host IPv4 address into a possibly truncated guest buffer
         * @param buffer The destination bytes
         * @param address The host address
         * @return The full guest IPv4 address size, or zero if no IPv4 address was returned
         */
        u32 WriteAddress(const span<u8> &buffer, const sockaddr_in &address) {
            if (address.sin_family != AF_INET)
                return 0;

            BsdSockAddrIn guest{sizeof(BsdSockAddrIn), AF_INET, address.sin_port, address.sin_addr.s_addr, {}};
            if (!buffer.empty())
                std::memcpy(buffer.data(), &guest, std::min(buffer.size(), sizeof(guest)));
            return sizeof(guest);
        }
    }

    IClient::IClient(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result IClient::RegisterClient(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        response.Push<i32>(0);
        return {};
    }

    Result IClient::StartMonitoring(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IClient::Socket(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 domain{request.Pop<i32>()};
        u32 guestType{request.Pop<u32>()};
        i32 protocol{request.Pop<i32>()};
        constexpr u32 CloseOnExecution{0x10000000};
        constexpr u32 NonBlocking{0x20000000};
        constexpr u32 TypeMask{0x0FFFFFFF};
        if (guestType & ~(TypeMask | CloseOnExecution | NonBlocking))
            return PushBsdResult(response, -1, EINVAL);

        i32 hostType{static_cast<i32>(guestType & TypeMask)};
        if (guestType & CloseOnExecution)
            hostType |= SOCK_CLOEXEC;
        if (guestType & NonBlocking)
            hostType |= SOCK_NONBLOCK;

        i32 fd{::socket(domain, hostType, protocol)};
        i32 errorCode{fd < 0 ? errno : 0};
        LOGI("File Descriptor {} with Domain {}, Type {}, Protocol {}", fd, domain, guestType, protocol);
        if (fd < 0)
            LOGE("Error creating socket: {}", strerror(errorCode));
        return PushBsdResult(response, fd, errorCode);
    }

    Result IClient::Poll(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fdsCount{request.Pop<i32>()};
        i32 timeout{request.Pop<i32>()};
        if (fdsCount < 0)
            return PushBsdResult(response, -1, EINVAL);
        if (fdsCount == 0)
            return PushBsdResultErrno(response, poll(nullptr, 0, timeout));

        auto input{request.inputBuf.at(0)};
        auto output{request.outputBuf.at(0)};
        if (static_cast<size_t>(fdsCount) > input.size() / sizeof(pollfd) || static_cast<size_t>(fdsCount) > output.size() / sizeof(pollfd))
            return PushBsdResult(response, -1, EINVAL);

        std::vector<pollfd> fds{static_cast<size_t>(fdsCount)};
        std::memcpy(fds.data(), input.data(), fds.size() * sizeof(pollfd));
        for (auto &descriptor : fds) {
            constexpr i16 WriteBand{0x100};
            descriptor.events = static_cast<i16>((descriptor.events & ~WriteBand) | ((descriptor.events & WriteBand) ? POLLWRBAND : 0));
        }

        i32 result{poll(fds.data(), fds.size(), timeout)};
        PushBsdResultErrno(response, result);
        if (result >= 0) {
            size_t offset{offsetof(pollfd, events)};
            for (auto &descriptor : fds) {
                constexpr i16 WriteBand{0x100};
                descriptor.revents = static_cast<i16>((descriptor.revents & ~POLLWRBAND) | ((descriptor.revents & POLLWRBAND) ? WriteBand : 0));
                std::memcpy(&descriptor.events, input.data() + offset, sizeof(descriptor.events));
                offset += sizeof(pollfd);
            }
            std::memcpy(output.data(), fds.data(), fds.size() * sizeof(pollfd));
        }
        return {};
    }

    Result IClient::Recv(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{GetMessageFlags(request.Pop<u32>())};
        if (flags < 0)
            return PushBsdResult(response, -1, EOPNOTSUPP);

        ssize_t result{recv(fd, request.outputBuf.at(0).data(), request.outputBuf.at(0).size(), flags)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::RecvFrom(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{GetMessageFlags(request.Pop<u32>())};
        if (flags < 0) {
            PushBsdResult(response, -1, EOPNOTSUPP);
            response.Push<u32>(0);
            return {};
        }

        sockaddr_in address{};
        socklen_t addressLength{sizeof(address)};
        auto message{request.outputBuf.at(0)};
        ssize_t result{recvfrom(fd, message.data(), message.size(), flags, reinterpret_cast<sockaddr *>(&address), &addressLength)};
        PushBsdResultErrno(response, result);
        response.Push<u32>(result < 0 ? 0 : WriteAddress(request.outputBuf.at(1), address));
        return {};
    }

    Result IClient::Send(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{GetMessageFlags(request.Pop<u32>())};
        if (flags < 0)
            return PushBsdResult(response, -1, EOPNOTSUPP);

        ssize_t result{send(fd, request.inputBuf.at(0).data(), request.inputBuf.at(0).size(), flags)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::SendTo(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{GetMessageFlags(request.Pop<u32>())};
        if (flags < 0)
            return PushBsdResult(response, -1, EOPNOTSUPP);

        auto message{request.inputBuf.at(0)};
        auto addressBuffer{request.inputBuf.at(1)};
        sockaddr_in address{};
        if (!addressBuffer.empty()) {
            i32 errorCode{ReadAddress(addressBuffer, address)};
            if (errorCode)
                return PushBsdResult(response, -1, errorCode);
        }

        ssize_t result{sendto(fd, message.data(), message.size(), flags, addressBuffer.empty() ? nullptr : reinterpret_cast<sockaddr *>(&address), addressBuffer.empty() ? 0 : sizeof(address))};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Accept(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        sockaddr_in address{};
        socklen_t addressLength{sizeof(address)};
        i32 result{::accept(fd, reinterpret_cast<sockaddr *>(&address), &addressLength)};
        PushBsdResultErrno(response, result);
        response.Push<u32>(result < 0 ? 0 : WriteAddress(request.outputBuf.at(0), address));
        return {};
    }

    Result IClient::Bind(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        sockaddr_in address{};
        i32 errorCode{ReadAddress(request.inputBuf.at(0), address)};
        if (errorCode)
            return PushBsdResult(response, -1, errorCode);

        i32 result{::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address))};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Connect(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        sockaddr_in address{};
        i32 errorCode{ReadAddress(request.inputBuf.at(0), address)};
        if (errorCode)
            return PushBsdResult(response, -1, errorCode);

        i32 result{::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address))};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::GetPeerName(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        sockaddr_in address{};
        socklen_t addressLength{sizeof(address)};
        i32 result{::getpeername(fd, reinterpret_cast<sockaddr *>(&address), &addressLength)};
        PushBsdResultErrno(response, result);
        response.Push<u32>(result < 0 ? 0 : WriteAddress(request.outputBuf.at(0), address));
        return {};
    }

    Result IClient::GetSockName(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        sockaddr_in address{};
        socklen_t addressLength{sizeof(address)};
        i32 result{::getsockname(fd, reinterpret_cast<sockaddr *>(&address), &addressLength)};
        PushBsdResultErrno(response, result);
        response.Push<u32>(result < 0 ? 0 : WriteAddress(request.outputBuf.at(0), address));
        return {};
    }

    Result IClient::GetSockOpt(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 level{request.Pop<i32>()};
        OptionName optionName{request.Pop<OptionName>()};
        i32 option{GetOption(level, optionName)};
        if (option < 0) {
            PushBsdResult(response, -1, ENOPROTOOPT);
            response.Push<u32>(0);
            return {};
        }
        if (level == 0xFFFF)
            level = SOL_SOCKET;

        socklen_t optionLength{static_cast<socklen_t>(request.outputBuf.at(0).size())};
        i32 result{getsockopt(fd, level, option, request.outputBuf.at(0).data(), &optionLength)};
        PushBsdResultErrno(response, result);
        response.Push<u32>(result < 0 ? 0 : optionLength);
        return {};
    }

    Result IClient::Listen(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 backlog{request.Pop<i32>()};
        i32 result{listen(fd, backlog)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Fcntl(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 cmd{request.Pop<i32>()};
        i32 arg{request.Pop<i32>()};
        constexpr i32 GuestNonBlocking{0x800};
        i32 status{fcntl(fd, F_GETFL)};
        if (status < 0)
            return PushBsdResultErrno(response, status);

        switch (cmd) {
            case 3:
                return PushBsdResult(response, (status & O_NONBLOCK) ? GuestNonBlocking : 0, 0);
            case 4:
                return PushBsdResultErrno(response, fcntl(fd, F_SETFL, (status & ~O_NONBLOCK) | ((arg & GuestNonBlocking) ? O_NONBLOCK : 0)));
            default:
                return PushBsdResult(response, -1, EOPNOTSUPP);
        }
    }

    Result IClient::SetSockOpt(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 level{request.Pop<i32>()};
        OptionName optionName{request.Pop<OptionName>()};
        auto value{request.inputBuf.at(0)};
        if (level == 0xFFFF && optionName == OptionName::NoOffload) {
            if (value.size() < sizeof(i32))
                return PushBsdResult(response, -1, EINVAL);

            // The backend has no socket offload to disable. Validate the socket without storing synthetic state.
            i32 socketType{};
            socklen_t typeLength{sizeof(socketType)};
            return PushBsdResultErrno(response, getsockopt(fd, SOL_SOCKET, SO_TYPE, &socketType, &typeLength));
        }

        i32 option{GetOption(level, optionName)};
        if (option < 0)
            return PushBsdResult(response, -1, ENOPROTOOPT);
        if (level == 0xFFFF)
            level = SOL_SOCKET;

        i32 result{setsockopt(fd, level, option, value.data(), static_cast<socklen_t>(value.size()))};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Shutdown(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 how{request.Pop<i32>()};
        i32 result{shutdown(fd, how)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::ShutdownAllSockets(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IClient::Write(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        ssize_t result{::write(fd, request.inputBuf.at(0).data(), request.inputBuf.at(0).size())};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Read(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        ssize_t result{::read(fd, request.outputBuf.at(0).data(), request.outputBuf.at(0).size())};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::Close(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 result{close(fd)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::EventFd(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        u32 flags{request.Pop<u32>()};
        request.Skip<u32>();
        u64 initialValue{request.Pop<u64>()};
        constexpr u32 Semaphore{1};
        constexpr u32 NonBlocking{4};
        if ((flags & ~(Semaphore | NonBlocking)) || initialValue == std::numeric_limits<u64>::max())
            return PushBsdResult(response, -1, EINVAL);

        i32 hostFlags{};
        if (flags & Semaphore)
            hostFlags |= EFD_SEMAPHORE;
        if (flags & NonBlocking)
            hostFlags |= EFD_NONBLOCK;

        i32 fd{eventfd(0, hostFlags)};
        if (fd < 0)
            return PushBsdResultErrno(response, fd);

        if (initialValue) {
            ssize_t result{::write(fd, &initialValue, sizeof(initialValue))};
            if (result < 0) {
                i32 errorCode{errno};
                ::close(fd);
                return PushBsdResult(response, -1, errorCode);
            }
        }
        return PushBsdResult(response, fd, 0);
    }

    Result IClient::PushBsdResult(ipc::IpcResponse &response, i32 result, i32 errorCode) {
        if (errorCode != 0)
            result = -1;

        response.Push(result);
        response.Push(errorCode);
        return {};
    }

    Result IClient::PushBsdResultErrno(ipc::IpcResponse &response, i64 result) {
        i32 errorCode{result < 0 ? errno : 0};
        if (result > std::numeric_limits<i32>::max())
            return PushBsdResult(response, -1, EOVERFLOW);
        return PushBsdResult(response, static_cast<i32>(result), errorCode);
    }

    i32 IClient::GetOption(i32 level, OptionName optionName) {
        if (level == IPPROTO_TCP && static_cast<u32>(optionName) == 1)
            return TCP_NODELAY;
        if (level != 0xFFFF)
            return -1;

        switch (optionName) {
            case OptionName::ReuseAddr: return SO_REUSEADDR;
            case OptionName::Broadcast: return SO_BROADCAST;
            case OptionName::Linger: return SO_LINGER;
            case OptionName::SndBuf: return SO_SNDBUF;
            case OptionName::RcvBuf: return SO_RCVBUF;
            case OptionName::SndTimeo: return SO_SNDTIMEO;
            case OptionName::RcvTimeo: return SO_RCVTIMEO;
            case OptionName::Error: return SO_ERROR;
            case OptionName::Type: return SO_TYPE;
            default: return -1;
        }
    }
}
