#include "packet_ref_internal.h"

static int pool_shape_valid(const p2p_packet_pool_v1 *pool)
{
    uint32_t total;
    if (pool == 0 || pool->base == 0 || pool->generation == 0 ||
        pool->used == 0 || pool->stride == 0 || pool->count == 0 ||
        pool->control_count > pool->count)
        return 0;
    total = (uint32_t)pool->headroom + (uint32_t)pool->tailroom;
    return total <= (uint32_t)pool->stride;
}

int p2p_packet_pool_config_valid(const p2p_packet_pool_config_v1 *config)
{
    uint32_t total_count;
    uint32_t reserved;
    if (config == 0 || config->stride == 0 ||
        config->data_count == 0)
        return 0;
    total_count = (uint32_t)config->data_count +
                  (uint32_t)config->control_count;
    reserved = (uint32_t)config->headroom + (uint32_t)config->tailroom;
    /* The V1 token has a 16-bit slot field; zero is reserved in the token. */
    return total_count <= 65535u && reserved <= (uint32_t)config->stride;
}

int p2p_packet_pool_storage_bytes(const p2p_packet_pool_config_v1 *config,
                                  uint32_t *bytes)
{
    uint32_t count;
    if (bytes == 0 || !p2p_packet_pool_config_valid(config))
        return 0;
    count = (uint32_t)config->data_count + (uint32_t)config->control_count;
    *bytes = count * (uint32_t)config->stride;
    return 1;
}

int p2p_packet_pool_init_config(p2p_packet_pool_v1 *pool, uint8_t *storage,
                                const p2p_packet_pool_config_v1 *config,
                                uint16_t *generation, uint8_t *used)
{
    uint16_t i;
    uint32_t total_count;
    if (pool == 0 || storage == 0 || generation == 0 || used == 0 ||
        !p2p_packet_pool_config_valid(config))
        return 0;
    total_count = (uint32_t)config->data_count +
                  (uint32_t)config->control_count;
    pool->base = storage;
    pool->stride = config->stride;
    pool->count = (uint16_t)total_count;
    pool->headroom = config->headroom;
    pool->tailroom = config->tailroom;
    pool->control_count = config->control_count;
    pool->generation = generation;
    pool->used = used;
    pool->free_slots = 0;
    pool->fifo[P2P_PACKET_POOL_DATA] = (p2p_packet_free_fifo_v1){0, config->data_count};
    pool->fifo[P2P_PACKET_POOL_CONTROL] = (p2p_packet_free_fifo_v1){config->data_count,
                                                                 config->control_count};
    for (i = 0; i < pool->count; ++i) {
        generation[i] = 1u;
        used[i] = 0u;
    }
    return 1;
}

int p2p_packet_pool_init_indexed(p2p_packet_pool_v1 *pool, uint8_t *storage,
                                 const p2p_packet_pool_config_v1 *config,
                                 uint16_t *generation, uint8_t *used,
                                 uint16_t *free_slots, uint32_t entry_count)
{
    uint16_t i;
    if (!free_slots || !config ||
        entry_count < (uint32_t)config->data_count + config->control_count ||
        !p2p_packet_pool_init_config(pool, storage, config, generation, used))
        return 0;
    for (i = 0; i < pool->count; ++i)
        free_slots[i] = i;
    pool->free_slots = free_slots;
    return 1;
}

int p2p_packet_pool_init(p2p_packet_pool_v1 *pool, uint8_t *storage,
                         uint16_t stride, uint16_t count,
                         uint16_t headroom, uint16_t tailroom,
                         uint16_t *generation, uint8_t *used)
{
    p2p_packet_pool_config_v1 config;
    config.stride = stride;
    config.data_count = count;
    config.control_count = 0;
    config.headroom = headroom;
    config.tailroom = tailroom;
    return p2p_packet_pool_init_config(pool, storage, &config,
                                       generation, used);
}

static uint32_t make_token(uint16_t slot, uint16_t generation)
{
    return ((uint32_t)generation << 16) | ((uint32_t)slot + 1u);
}

static int decode_ref(const p2p_packet_pool_v1 *pool,
                      const p2p_packet_ref_v1 *ref, uint16_t *slot)
{
    uint32_t low;
    uint16_t generation;
    if (!pool_shape_valid(pool) || ref == 0 || slot == 0)
        return 0;
    low = ref->token & 0xffffu;
    generation = (uint16_t)(ref->token >> 16);
    if (generation == 0 || low == 0 || low > (uint32_t)pool->count)
        return 0;
    *slot = (uint16_t)(low - 1u);
    if (pool->used[*slot] == 0 || pool->generation[*slot] != generation)
        return 0;
    return (uint32_t)ref->offset + (uint32_t)ref->length <=
           (uint32_t)pool->stride;
}

static int ref_to_view(const p2p_packet_pool_v1 *pool,
                       const p2p_packet_ref_v1 *ref,
                       uint16_t *slot, p2p_packet_view_v1 *view)
{
    if (view == 0 || !decode_ref(pool, ref, slot))
        return 0;
    view->base = pool->base + (uint32_t)(*slot) * pool->stride;
    view->capacity = pool->stride;
    view->offset = ref->offset;
    view->length = ref->length;
    view->flags = 0;
    return 1;
}

static p2p_packet_pool_result acquire_slot(p2p_packet_pool_v1 *pool,
    p2p_packet_pool_class_v1 class_id, p2p_packet_ref_v1 *ref)
{
    uint16_t i;
    uint16_t first;
    uint16_t end;
    uint16_t data_count;
    if (!pool_shape_valid(pool) || ref == 0 ||
        (class_id != P2P_PACKET_POOL_DATA &&
         class_id != P2P_PACKET_POOL_CONTROL))
        return P2P_PACKET_POOL_INVALID_ARGUMENT;
    data_count = (uint16_t)(pool->count - pool->control_count);
    if (class_id == P2P_PACKET_POOL_CONTROL) {
        first = data_count;
        end = pool->count;
    } else {
        first = 0;
        end = data_count;
    }
    if (pool->free_slots) {
        p2p_packet_free_fifo_v1 *q = &pool->fifo[class_id];
        if (!q->count)
            return P2P_PACKET_POOL_EXHAUSTED;
        i = pool->free_slots[q->head];
        if (++q->head == end)
            q->head = first;
        --q->count;
    } else {
        for (i = first; i < end && pool->used[i]; ++i)
            ;
        if (i == end)
            return P2P_PACKET_POOL_EXHAUSTED;
    }
    pool->used[i] = 1u;
    ref->token = make_token(i, pool->generation[i]);
    ref->offset = pool->headroom;
    ref->length = 0;
    return P2P_PACKET_POOL_OK;
}

p2p_packet_pool_result p2p_packet_pool_acquire(p2p_packet_pool_v1 *pool,
    p2p_packet_pool_class_v1 class_id, p2p_packet_lease_v1 *lease)
{
    p2p_packet_pool_result result;
    if (!lease)
        return P2P_PACKET_POOL_INVALID_ARGUMENT;
    result = acquire_slot(pool, class_id, &lease->ref);
    if (result == P2P_PACKET_POOL_OK)
        lease->owner = pool;
    return result;
}

int p2p_packet_ref_acquire_class(p2p_packet_pool_v1 *pool,
                                 p2p_packet_pool_class_v1 class_id,
                                 p2p_packet_ref_v1 *ref)
{
    return acquire_slot(pool, class_id, ref) == P2P_PACKET_POOL_OK;
}

int p2p_packet_ref_acquire(p2p_packet_pool_v1 *pool,
                           p2p_packet_ref_v1 *ref)
{
    return p2p_packet_ref_acquire_class(pool, P2P_PACKET_POOL_DATA, ref);
}

int p2p_packet_ref_release(p2p_packet_pool_v1 *pool,
                           p2p_packet_ref_v1 *ref)
{
    uint16_t slot;
    uint16_t next;
    if (!decode_ref(pool, ref, &slot))
        return 0;
    if (pool->free_slots) {
        uint16_t data = (uint16_t)(pool->count - pool->control_count);
        int control = slot >= data;
        p2p_packet_free_fifo_v1 *q = &pool->fifo[control ? P2P_PACKET_POOL_CONTROL :
                                                         P2P_PACKET_POOL_DATA];
        /* The validated live slot guarantees room. Wrap at most once. */
        uint32_t tail = (uint32_t)q->head + q->count;
        if (tail >= (control ? pool->count : data))
            tail -= control ? pool->control_count : data;
        pool->free_slots[tail] = slot;
        ++q->count;
    }
    pool->used[slot] = 0u;
    next = (uint16_t)(pool->generation[slot] + 1u);
    pool->generation[slot] = next == 0 ? 1u : next;
    ref->token = 0;
    ref->offset = 0;
    ref->length = 0;
    return 1;
}

p2p_packet_pool_result p2p_packet_pool_release(p2p_packet_pool_v1 *pool,
    p2p_packet_lease_v1 *lease)
{
    if (!pool_shape_valid(pool) || !lease)
        return P2P_PACKET_POOL_INVALID_ARGUMENT;
    if (lease->owner != pool)
        return P2P_PACKET_POOL_INVALID_RETURN;
    /* Keep owner as a marker for a consumed lease, unlike a zero initializer. */
    if (!lease->ref.token && !lease->ref.offset && !lease->ref.length)
        return P2P_PACKET_POOL_ALREADY_RELEASED;
    if (!p2p_packet_ref_release(pool, &lease->ref))
        return P2P_PACKET_POOL_INVALID_RETURN;
    return P2P_PACKET_POOL_OK;
}

int p2p_packet_ref_view(const p2p_packet_pool_v1 *pool,
                        const p2p_packet_ref_v1 *ref,
                        p2p_packet_view_v1 *view)
{
    uint16_t slot;
    return ref_to_view(pool, ref, &slot, view);
}

static int update_ref(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                      p2p_packet_access access, uint16_t count, int operation,
                      uint8_t **space)
{
    p2p_packet_view_v1 view;
    uint16_t slot;
    int ok;
    if (!ref_to_view(pool, ref, &slot, &view))
        return 0;
    if (operation == 1)
        ok = p2p_packet_view_push(&view, access, count, space);
    else if (operation == 2)
        ok = p2p_packet_view_pull(&view, access, count);
    else if (operation == 3)
        ok = p2p_packet_view_put(&view, access, count, space);
    else
        ok = p2p_packet_view_trim(&view, access, count);
    if (ok) {
        ref->offset = view.offset;
        ref->length = view.length;
    }
    return ok;
}

int p2p_packet_ref_push(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count,
                        uint8_t **space)
{
    return update_ref(pool, ref, access, count, 1, space);
}

int p2p_packet_ref_pull(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count)
{
    return update_ref(pool, ref, access, count, 2, 0);
}

int p2p_packet_ref_put(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                       p2p_packet_access access, uint16_t count,
                       uint8_t **space)
{
    return update_ref(pool, ref, access, count, 3, space);
}

int p2p_packet_ref_trim(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count)
{
    return update_ref(pool, ref, access, count, 4, 0);
}
