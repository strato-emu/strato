// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <vector>
#include <fcntl.h>
#include <poll.h>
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
        i32 type{request.Pop<i32>()};
        i32 protocol{request.Pop<i32>()};
        i32 fd{::socket(domain, type, protocol)};
        i32 errorCode{fd < 0 ? errno : 0};
        LOGI("File Descriptor {} with Domain {}, Type {}, Protocol {}", fd, domain, type, protocol);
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
        i32 flags{request.Pop<i32>()};

        ssize_t result{recv(fd, request.outputBuf.at(0).data(), request.outputBuf.at(0).size(), flags)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::RecvFrom(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{request.Pop<i32>()};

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
        i32 flags{request.Pop<i32>()};

        ssize_t result{send(fd, request.inputBuf.at(0).data(), request.inputBuf.at(0).size(), flags)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::SendTo(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 flags{request.Pop<i32>()};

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
        if (level == 0xFFFF)
            level = SOL_SOCKET;

        socklen_t optionLength{static_cast<socklen_t>(request.outputBuf.at(0).size())};
        i32 result{getsockopt(fd, level, GetOption(optionName), request.outputBuf.at(0).data(), &optionLength)};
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
        i32 result{fcntl(fd, cmd, arg)};
        return PushBsdResultErrno(response, result);
    }

    Result IClient::SetSockOpt(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        i32 fd{request.Pop<i32>()};
        i32 level{request.Pop<i32>()};
        OptionName optionName{request.Pop<OptionName>()};
        if (level == 0xFFFF)
            level = SOL_SOCKET;
        i32 result{setsockopt(fd, level, GetOption(optionName), request.inputBuf.at(0).data(), static_cast<socklen_t>(request.inputBuf.at(0).size()))};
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
        return PushBsdResult(response, 1, 0);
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

    i32 IClient::GetOption(OptionName optionName) {
        switch (optionName) {
            case OptionName::ReuseAddr: return SO_REUSEADDR;
            case OptionName::Broadcast: return SO_BROADCAST;
            case OptionName::Linger: return SO_LINGER;
            case OptionName::SndBuf: return SO_SNDBUF;
            case OptionName::RcvBuf: return SO_RCVBUF;
            case OptionName::SndTimeo: return SO_SNDTIMEO;
            case OptionName::RcvTimeo: return SO_RCVTIMEO;
            default: return -1;
        }
    }
}
