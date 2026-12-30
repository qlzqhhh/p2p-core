#include "packet_view_internal.h"

int p2p_packet_view_valid(const p2p_packet_view_v1 *view)
{
    uint32_t end;
    if (view == 0 || view->base == 0)
        return 0;
    end = (uint32_t)view->offset + (uint32_t)view->length;
    return end <= (uint32_t)view->capacity;
}

int p2p_packet_view_data(const p2p_packet_view_v1 *view,
                         const uint8_t **data, uint16_t *length)
{
    if (!p2p_packet_view_valid(view) || data == 0 || length == 0)
        return 0;
    *data = view->base + view->offset;
    *length = view->length;
    return 1;
}

uint16_t p2p_packet_view_headroom(const p2p_packet_view_v1 *view)
{
    return p2p_packet_view_valid(view) ? view->offset : 0;
}

uint16_t p2p_packet_view_tailroom(const p2p_packet_view_v1 *view)
{
    uint32_t end;
    if (!p2p_packet_view_valid(view))
        return 0;
    end = (uint32_t)view->offset + (uint32_t)view->length;
    return (uint16_t)((uint32_t)view->capacity - end);
}

static int writable_valid(const p2p_packet_view_v1 *view,
                          p2p_packet_access access)
{
    return access == P2P_PACKET_READ_WRITE && p2p_packet_view_valid(view);
}

int p2p_packet_view_push(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count, uint8_t **space)
{
    if (!writable_valid(view, access) || count > view->offset || space == 0)
        return 0;
    view->offset = (uint16_t)(view->offset - count);
    view->length = (uint16_t)(view->length + count);
    *space = view->base + view->offset;
    return 1;
}

int p2p_packet_view_pull(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count)
{
    if (!writable_valid(view, access) || count > view->length)
        return 0;
    view->offset = (uint16_t)(view->offset + count);
    view->length = (uint16_t)(view->length - count);
    return 1;
}

int p2p_packet_view_put(p2p_packet_view_v1 *view, p2p_packet_access access,
                        uint16_t count, uint8_t **space)
{
    uint32_t end;
    if (!writable_valid(view, access) || space == 0 ||
        count > p2p_packet_view_tailroom(view))
        return 0;
    end = (uint32_t)view->offset + (uint32_t)view->length;
    *space = view->base + end;
    view->length = (uint16_t)(view->length + count);
    return 1;
}

int p2p_packet_view_trim(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count)
{
    if (!writable_valid(view, access) || count > view->length)
        return 0;
    view->length = (uint16_t)(view->length - count);
    return 1;
}
