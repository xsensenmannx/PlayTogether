#pragma once

#include <stddef.h>

#define MINIUPNPC_API_VERSION 18
#define UPNPDISCOVER_SUCCESS 0
#define UPNPCOMMAND_SUCCESS 0

struct UPNPDev
{
    struct UPNPDev *pNext;
    char *descURL;
    char *st;
};

struct UPNPUrls
{
    char *controlURL;
    char *ipcondescURL;
    char *controlURL_CIF;
    char *controlURL_6FC;
    char *rootdescURL;
};

struct IGDdatas_service
{
    char servicetype[128];
    char servicetype2[128];
};

struct IGDdatas
{
    struct IGDdatas_service first;
    struct IGDdatas_service second;
};

static inline struct UPNPDev *upnpDiscover(int delay, const char *multicastif,
    const char *minissdpdsock, int localport, int ipv6, unsigned char ttl,
    int *error)
{
    (void)delay;
    (void)multicastif;
    (void)minissdpdsock;
    (void)localport;
    (void)ipv6;
    (void)ttl;
    if (error)
        *error = -1;
    return NULL;
}

static inline int UPNP_GetValidIGD(struct UPNPDev *devlist, struct UPNPUrls *urls,
    struct IGDdatas *data, char *lanaddr, int lanaddrlen,
    char *extaddr, int extaddrlen)
{
    (void)devlist;
    (void)urls;
    (void)data;
    (void)lanaddr;
    (void)lanaddrlen;
    (void)extaddr;
    (void)extaddrlen;
    return 0;
}

static inline int UPNP_GetExternalIPAddress(const char *controlURL,
    const char *servicetype, char *extIpAdd)
{
    (void)controlURL;
    (void)servicetype;
    (void)extIpAdd;
    return -1;
}

static inline int UPNP_AddPortMapping(const char *controlURL,
    const char *servicetype, const char *extPort, const char *inPort,
    const char *inClient, const char *desc, const char *proto,
    const char *remoteHost, const char *leaseDuration, ...)
{
    (void)controlURL;
    (void)servicetype;
    (void)extPort;
    (void)inPort;
    (void)inClient;
    (void)desc;
    (void)proto;
    (void)remoteHost;
    (void)leaseDuration;
    return -1;
}

static inline int UPNP_DeletePortMapping(const char *controlURL,
    const char *servicetype, const char *extPort, const char *proto,
    const char *remoteHost)
{
    (void)controlURL;
    (void)servicetype;
    (void)extPort;
    (void)proto;
    (void)remoteHost;
    return -1;
}

static inline void freeUPNPDevlist(struct UPNPDev *devlist)
{
    (void)devlist;
}

static inline const char *strupnperror(int error)
{
    (void)error;
    return "UPnP disabled";
}
