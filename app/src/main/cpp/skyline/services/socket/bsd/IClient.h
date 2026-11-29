// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <netinet/in.h>
#include <services/serviceman.h>

namespace skyline::service::socket {
    /**
     * @brief Horizon socket-level options supported by the Linux backend
     */
    enum class OptionName : u32 {
        ReuseAddr = 0x4, //!< Allows local address reuse
        Broadcast = 0x20, //!< Permits broadcast datagrams
        Linger = 0x80, //!< Controls pending data on close
        SndBuf = 0x1001, //!< Send buffer size
        RcvBuf = 0x1002, //!< Receive buffer size
        SndTimeo = 0x1005, //!< Blocking send timeout
        RcvTimeo = 0x1006, //!< Blocking receive timeout
        Error = 0x1007, //!< Retrieves and clears the pending socket error
        Type = 0x1008, //!< Retrieves the socket type
        NoOffload = 0x4000, //!< Disables socket offload when setting this option
    };

    /**
     * @brief IClient or bsd:u is used by applications create network sockets
     * @url https://switchbrew.org/wiki/Sockets_services#bsd:u.2C_bsd:s
     */
    class IClient : public BaseService {
      public:
        IClient(const DeviceState &state, ServiceManager &manager);

        /**
         * @brief Initializes a socket client with the given parameters
         * @url https://switchbrew.org/wiki/Sockets_services#Initialize
         */
        Result RegisterClient(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Starts the monitoring of the socket
         */
        Result StartMonitoring(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Creates a socket from the guest domain, type, creation flags and protocol
         * @return A successful IPC result with the descriptor or BSD error in the response
         */
        Result Socket(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Polls the socket for events
         * @return A successful IPC result with the operation result in the response
         */
        Result Poll(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Receives message from the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Recv(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Receives message from the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result RecvFrom(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Transmits one or more messages to the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Send(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Transmits one or more messages to the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result SendTo(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Accepts a connection on the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Accept(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Assigns the local protocol address to a socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Bind(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Initiates a connection on a socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Connect(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Retrieves the address of the peer to which a socket is connected
         * @return A successful IPC result with the operation result in the response
         */
        Result GetPeerName(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Retrieves the current local address of the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result GetSockName(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Retrieves socket options
         * @return A successful IPC result with the operation result in the response
         */
        Result GetSockOpt(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Places a socket in a state in which it is listening for an incoming connection
         * @return A successful IPC result with the operation result in the response
         */
        Result Listen(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Performs a control operation on an open file descriptor
         * @url https://switchbrew.org/wiki/Sockets_services#Fcntl
         * @return A successful IPC result with the status flags or BSD error in the response
         */
        Result Fcntl(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Manipulates the options associated with a socket
         * @return A successful IPC result with the operation result in the response
         */
        Result SetSockOpt(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Shutdowns the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Shutdown(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Shutdowns all sockets
         */
        Result ShutdownAllSockets(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Writes bytes to a socket or event counter
         * @return A successful IPC result with the operation result in the response
         */
        Result Write(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Reads bytes from a socket or event counter
         * @return A successful IPC result with the operation result in the response
         */
        Result Read(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Closes the socket
         * @return A successful IPC result with the operation result in the response
         */
        Result Close(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Creates an event counter from flags at offset 0 and an initial value at offset 8
         * @return A successful IPC result with the descriptor or BSD error in the response
         */
        Result EventFd(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        /**
         * @brief Appends the 32-bit BSD result and error fields
         * @param response The IPC response receiving both fields
         * @param result The operation result
         * @param errorCode The Linux error code, or zero on success
         * @return A successful IPC result
         */
        Result PushBsdResult(ipc::IpcResponse &response, i32 result, i32 errorCode);

        /**
         * @brief Appends a syscall result, reading errno only when the syscall failed
         * @param response The IPC response receiving both fields
         * @param result The host syscall result
         * @return A successful IPC result
         */
        Result PushBsdResultErrno(ipc::IpcResponse &response, i64 result);

        /**
         * @brief Translates a supported option at its guest protocol level
         * @param level The Horizon protocol level
         * @param optionName The guest option identifier
         * @return The host option identifier, or -1 for an unsupported option
         */
        i32 GetOption(i32 level, OptionName optionName);

        SERVICE_DECL(
            SFUNC(0x0, IClient, RegisterClient),
            SFUNC(0x1, IClient, StartMonitoring),
            SFUNC(0x2, IClient, Socket),
            SFUNC(0x6, IClient, Poll),
            SFUNC(0x8, IClient, Recv),
            SFUNC(0x9, IClient, RecvFrom),
            SFUNC(0xA, IClient, Send),
            SFUNC(0xB, IClient, SendTo),
            SFUNC(0xC, IClient, Accept),
            SFUNC(0xD, IClient, Bind),
            SFUNC(0xE, IClient, Connect),
            SFUNC(0xF, IClient, GetPeerName),
            SFUNC(0x10, IClient, GetSockName),
            SFUNC(0x11, IClient, GetSockOpt),
            SFUNC(0x12, IClient, Listen),
            SFUNC(0x14, IClient, Fcntl),
            SFUNC(0x15, IClient, SetSockOpt),
            SFUNC(0x16, IClient, Shutdown),
            SFUNC(0x17, IClient, ShutdownAllSockets),
            SFUNC(0x18, IClient, Write),
            SFUNC(0x19, IClient, Read),
            SFUNC(0x1A, IClient, Close),
            SFUNC(0x1F, IClient, EventFd)
        )
    };
}
