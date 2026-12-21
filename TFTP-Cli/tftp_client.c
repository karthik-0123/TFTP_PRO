#include "tftp_client.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RRQ 1
#define WRQ 2
#define DATA 3
#define ACK 4
#define ERROR 5

#define BLOCK_SIZE 512
#define MAX_PACKET (4 + BLOCK_SIZE)

static unsigned short read_u16(const unsigned char *buf)
{
    return (unsigned short)(((unsigned short)buf[0] << 8) | buf[1]);
}

static void write_u16(unsigned char *buf, unsigned short val)
{
    buf[0] = (unsigned char)(val >> 8);
    buf[1] = (unsigned char)(val & 0xFF);
}

static int send_request(int sockfd, const struct sockaddr_in *server_addr,
                        socklen_t server_len, const char *filename, int opcode)
{
    const char *mode = "octet";
    size_t name_len = strlen(filename);
    size_t mode_len = strlen(mode);
    size_t total_len = 2 + name_len + 1 + mode_len + 1;

    if (total_len > MAX_PACKET)
    {
        fprintf(stderr, "Filename too long\n");
        return -1;
    }

    unsigned char packet[MAX_PACKET];
    write_u16(packet, (unsigned short)opcode);
    memcpy(packet + 2, filename, name_len + 1);
    memcpy(packet + 2 + name_len + 1, mode, mode_len + 1);

    ssize_t sent = sendto(sockfd, packet, total_len, 0,
                          (const struct sockaddr *)server_addr, server_len);
    if (sent < 0)
    {
        perror("sendto");
        return -1;
    }
    return 0;
}

void connect_to_server(tftp_client_t *client, const char *ip, int port)
{
    if (!client || port <= 0 || port > 65535)
    {
        fprintf(stderr, "Invalid port number\n");
        return;
    }

    if (client->sockfd >= 0)
    {
        close(client->sockfd);
        client->sockfd = -1;
    }

    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0)
    {
        perror("socket");
        return;
    }

    memset(&client->server_addr, 0, sizeof(client->server_addr));
    client->server_addr.sin_family = AF_INET;
    client->server_addr.sin_port = htons((unsigned short)port);

    if (inet_pton(AF_INET, ip, &client->server_addr.sin_addr) != 1)
    {
        fprintf(stderr, "Invalid IP address\n");
        close(sockfd);
        return;
    }

    client->sockfd = sockfd;
    client->server_len = sizeof(client->server_addr);
    printf("Connected to %s:%d\n", ip, port);
}

void put_file(tftp_client_t *client, const char *filename)
{
    if (!client || client->sockfd < 0)
    {
        printf("Please connect first\n");
        return;
    }

    FILE *file = fopen(filename, "rb");
    if (!file)
    {
        perror("fopen");
        return;
    }

    if (send_request(client->sockfd, &client->server_addr, client->server_len, filename, WRQ) < 0)
    {
        fclose(file);
        return;
    }

    unsigned char reply[MAX_PACKET];
    struct sockaddr_in server = client->server_addr;
    socklen_t server_len = sizeof(server);

    /* Wait for ACK 0 from server TID */
    ssize_t received = recvfrom(client->sockfd, reply, sizeof(reply), 0,
                                (struct sockaddr *)&server, &server_len);
    if (received < 4 || read_u16(reply) != ACK || read_u16(reply + 2) != 0)
    {
        printf("Did not receive valid ACK 0\n");
        fclose(file);
        return;
    }

    unsigned char packet[MAX_PACKET];
    unsigned short block = 1;

    while (1)
    {
        size_t bytes = fread(packet + 4, 1, BLOCK_SIZE, file);
        write_u16(packet, DATA);
        write_u16(packet + 2, block);

        sendto(client->sockfd, packet, 4 + bytes, 0,
               (struct sockaddr *)&server, server_len);

        received = recvfrom(client->sockfd, reply, sizeof(reply), 0,
                            (struct sockaddr *)&server, &server_len);
        if (received < 4 || read_u16(reply) != ACK || read_u16(reply + 2) != block)
        {
            printf("Invalid ACK for block %u\n", block);
            fclose(file);
            return;
        }

        if (bytes < BLOCK_SIZE)
        {
            break;
        }
        block++;
    }

    fclose(file);
    printf("Upload finished\n");
}

void get_file(tftp_client_t *client, const char *filename)
{
    if (!client || client->sockfd < 0)
    {
        printf("Please connect first\n");
        return;
    }

    if (send_request(client->sockfd, &client->server_addr,
                     client->server_len, filename, RRQ) < 0)
    {
        return;
    }

    FILE *file = fopen(filename, "wb");
    if (!file)
    {
        perror("fopen");
        return;
    }

    unsigned char packet[MAX_PACKET];
    unsigned char ack[4];
    unsigned short expected_block = 1;
    struct sockaddr_in server = client->server_addr;
    socklen_t server_len = sizeof(server);

    while (1)
    {
        ssize_t received = recvfrom(client->sockfd, packet, sizeof(packet), 0,
                                    (struct sockaddr *)&server, &server_len);
        if (received < 4)
        {
            printf("Invalid packet received\n");
            fclose(file);
            return;
        }

        unsigned short opcode = read_u16(packet);
        unsigned short block = read_u16(packet + 2);

        if (opcode != DATA || block != expected_block)
        {
            printf("Unexpected packet (expected block %u)\n", expected_block);
            fclose(file);
            return;
        }

        size_t bytes = (size_t)(received - 4);
        if (bytes > 0)
        {
            fwrite(packet + 4, 1, bytes, file);
        }

        /* Send ACK to the server's transfer port */
        write_u16(ack, ACK);
        write_u16(ack + 2, block);
        sendto(client->sockfd, ack, sizeof(ack), 0,
               (struct sockaddr *)&server, server_len);

        if (bytes < BLOCK_SIZE)
        {
            break;
        }
        expected_block++;
    }

    fclose(file);
    printf("Download finished\n");
}

void disconnect(tftp_client_t *client)
{
    if (client && client->sockfd >= 0)
    {
        close(client->sockfd);
        client->sockfd = -1;
    }
}

int main(void)
{
    tftp_client_t client;
    memset(&client, 0, sizeof(client));
    client.sockfd = -1;

    int choice;
    int port;
    char ip[INET_ADDRSTRLEN];
    char filename[256];

    while (1)
    {
        printf("\n1. Connect\n2. Put\n3. Get\n4. Mode\n5. Exit\n");
        printf("Enter choice : ");
        if (scanf("%d", &choice) != 1)
        {
            break;
        }

        if (choice == 1)
        {
            printf("Server IP: ");
            scanf("%15s", ip);
            printf("Enter Port : ");
            scanf("%d", &port);
            connect_to_server(&client, ip, port);
        }
        else if (choice == 2 || choice == 3)
        {
            if (client.sockfd < 0)
            {
                printf("Please connect first\n");
                continue;
            }
            printf("Filename: ");
            scanf("%255s", filename);
            if (choice == 2)
            {
                put_file(&client, filename);
            }
            else
            {
                get_file(&client, filename);
            }
        }
        else if (choice == 4)
        {
            printf("Mode: octet\n");
        }
        else if (choice == 5)
        {
            break;
        }
        else
        {
            printf("Invalid choice\n");
        }
    }

    disconnect(&client);
    return 0;
}
