#include "utils.h"
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ----------------- Deque ----------------- //
#ifndef DEQUE_LIST_IMPL

static int deque_resize_map(Deque *dq, size_t new_capacity) {
    void ***new_map = realloc(dq->map, sizeof(void **) * new_capacity);
    if (!new_map) {
        fprintf(stderr, "Error: Failed to relloc Deque map array\n");
        return -1;
    }
    // Init new chunks as NULL;
    size_t old_capacity = dq->map_capacity;
    memset(new_map + old_capacity, 0,
           sizeof(void **) * (new_capacity - old_capacity));

    dq->map = new_map;
    dq->map_capacity = new_capacity;

    return 0;
}

static int deque_allocate_chunk(Deque *dq, size_t chunk_index) {
    if (dq->map[chunk_index] == NULL) {
        dq->map[chunk_index] = calloc(DEQUE_CHUNK_SIZE, sizeof(void *));
        if (!dq->map[chunk_index]) {
            fprintf(stderr, "Error: Failed to allocate memory for new chunk\n");
            return -1;
        }
        dq->allocated_chunks++;
    }
    return 0;
}

Deque *deque_create(void) {
    Deque *dq = (Deque *)malloc(sizeof(Deque));
    if (!dq)
        return NULL;

    dq->map_capacity = DEQUE_MAP_CAPACITY;
    dq->allocated_chunks = 0;
    dq->map = (void ***)malloc(sizeof(void **) * dq->map_capacity);
    if (!dq->map) {
        free(dq);
        return NULL;
    }

    memset(dq->map, 0, sizeof(void **) * dq->map_capacity);
    dq->front_chunk = dq->back_chunk = dq->map_capacity / 2;
    dq->front_pos = dq->back_pos = 0;
    dq->size = 0;

    if (deque_allocate_chunk(dq, dq->front_chunk) != 0) {
        free(dq->map);
        free(dq);
        return NULL;
    }

    return dq;
}

void deque_clear(Deque *dq, void (*free_func)(void *)) {
    if (!dq)
        return;

    if (free_func) {
        for (size_t i = 0; i < dq->size; ++i) {
            void *element = deque_at(dq, i);
            if (element) {
                free_func(element);
            }
        }
    }

    // Reset chunks
    dq->front_chunk = dq->map_capacity / 2;
    dq->back_chunk = dq->map_capacity / 2;
    dq->front_pos = 0;
    dq->back_pos = 0;
    dq->size = 0;

    // Zero all chunks
    for (size_t i = 0; i < dq->map_capacity; ++i) {
        if (dq->map[i]) {
            memset(dq->map[i], 0, sizeof(void *) * DEQUE_CHUNK_SIZE);
        }
    }
}

void deque_destroy(Deque *dq, void (*free_func)(void *)) {
    if (!dq)
        return;

    for (size_t i = 0; i < dq->map_capacity; ++i) {
        if (dq->map[i]) {
            if (free_func) {
                for (size_t j = 0; j < DEQUE_CHUNK_SIZE; ++j) {
                    if (dq->map[i][j]) {
                        free_func(dq->map[i][j]);
                    }
                }
            }
            free(dq->map[i]);
        }
    }
    free(dq->map);
    free(dq);
}

int deque_is_empty(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }
    return (dq->size == 0);
}

size_t deque_size(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return 0;
    }
    return dq->size;
}

void *deque_at(Deque *dq, size_t index) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (index >= dq->size) {
        fprintf(stderr, "Error: Index is out or range\n");
        return NULL;
    }
    size_t global_pos = dq->front_pos + index;
    size_t chunk = dq->front_chunk + (global_pos / DEQUE_CHUNK_SIZE);
    size_t pos = global_pos % DEQUE_CHUNK_SIZE;
    return dq->map[chunk][pos];
}

int deque_insert(Deque *dq, size_t index, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    if (index > dq->size) {
        fprintf(stderr, "Error: Index is out of range\n");
        return -1;
    }
    if (index == 0) {
        return deque_push_front(dq, element);
    } else if (index == dq->size) {
        return deque_push_back(dq, element);
    }

    size_t global_pos = dq->front_pos + index;
    size_t chunk = dq->front_chunk + (global_pos / DEQUE_CHUNK_SIZE);
    size_t pos = global_pos % DEQUE_CHUNK_SIZE;

    // Create new place
    if (deque_push_back(dq, NULL) != 0) {
        return -1;
    }

    // Shift right
    for (size_t i = dq->size - 1; i > index; --i) {
        void *tmp = deque_at(dq, i - 1);

        size_t dest_global_pos = dq->front_pos + i;
        size_t dest_chunk =
            dq->front_chunk + (dest_global_pos / DEQUE_CHUNK_SIZE);
        size_t dest_pos = dest_global_pos % DEQUE_CHUNK_SIZE;

        dq->map[dest_chunk][dest_pos] = tmp;
    }

    dq->map[chunk][pos] = element;

    return 0;
}

void *deque_erase(Deque *dq, size_t index) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (index >= dq->size) {
        fprintf(stderr, "Error: Index out of range.\n");
        return NULL;
    }

    if (index == 0) {
        return deque_pop_front(dq);
    } else if (index == dq->size - 1) {
        return deque_pop_back(dq);
    }

    // Get element that we erase
    void *erased_element = deque_at(dq, index);
    if (!erased_element) {
        return NULL;
    }

    // Shift left
    for (size_t i = index; i < dq->size - 1; ++i) {
        void *tmp = deque_at(dq, i + 1);

        size_t dest_global_pos = dq->front_pos + i;
        size_t dest_chunk =
            dq->front_chunk + (dest_global_pos / DEQUE_CHUNK_SIZE);
        size_t dest_pos = dest_global_pos % DEQUE_CHUNK_SIZE;

        dq->map[dest_chunk][dest_pos] = tmp;
    }

    deque_pop_back(dq);

    return erased_element;
}

void *deque_front(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    return dq->map[dq->front_chunk][dq->front_pos];
}

void *deque_back(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    return dq->map[dq->back_chunk][(dq->back_pos == 0) ? DEQUE_CHUNK_SIZE - 1
                                                       : dq->back_pos - 1];
}

int deque_push_front(Deque *dq, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    if (dq->front_chunk == 0 && dq->front_pos == 0) {
        size_t old_map_capacity = dq->map_capacity;
        if (deque_resize_map(dq, old_map_capacity * 2) != 0)
            return -1;

        memmove(dq->map + old_map_capacity, dq->map,
                sizeof(void **) * old_map_capacity);
        memset(dq->map, 0, sizeof(void **) * old_map_capacity);
        dq->front_chunk += old_map_capacity;
        dq->back_chunk += old_map_capacity;
    }

    if (dq->front_pos == 0) {
        dq->front_chunk--;
        dq->front_pos = DEQUE_CHUNK_SIZE - 1;
    } else {
        dq->front_pos--;
    }

    if (dq->front_chunk >= dq->map_capacity) {
        fprintf(stderr, "Error: front_chunk out of map capacity\n");
        return -1;
    }

    // Ensure the chunk is allocated
    if (deque_allocate_chunk(dq, dq->front_chunk) != 0) {
        return -1;
    }
    dq->map[dq->front_chunk][dq->front_pos] = element;
    dq->size++;

    return 0;
}

void *deque_pop_front(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }
    void *element = dq->map[dq->front_chunk][dq->front_pos];
    dq->map[dq->front_chunk][dq->front_pos] = NULL;
    dq->front_pos++;
    dq->size--;

    if (dq->front_pos == DEQUE_CHUNK_SIZE) {
        // Optional to free chunk
        dq->front_chunk++;
        dq->front_pos = 0;
    }
    return element;
}

int deque_push_back(Deque *dq, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    if (dq->back_chunk + 1 >= dq->map_capacity) {
        size_t old_map_capacity = dq->map_capacity;
        if (deque_resize_map(dq, old_map_capacity * 2) != 0)
            return -1;
    }

    if (dq->back_pos == DEQUE_CHUNK_SIZE) {
        dq->back_chunk++;
        dq->back_pos = 0;
    }

    if (dq->back_chunk >= dq->map_capacity) {
        fprintf(stderr, "Error: back_chunk out of map capacity\n");
        return -1;
    }

    if (deque_allocate_chunk(dq, dq->back_chunk) != 0) {
        return -1;
    }

    dq->map[dq->back_chunk][dq->back_pos++] = element;
    dq->size++;

    return 0;
}

void *deque_pop_back(Deque *dq) {
    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    if (dq->back_pos == 0) {
        dq->back_chunk--;
        dq->back_pos = DEQUE_CHUNK_SIZE;
    }

    dq->back_pos--;
    void *element = dq->map[dq->back_chunk][dq->back_pos];
    dq->map[dq->back_chunk][dq->back_pos] = NULL;
    dq->size--;

    return element;
}
#else
// ----------------- Deque doubly linked list -----------------

Deque *deque_create(void) {
    Deque *dq = (Deque *)malloc(sizeof(Deque));
    if (!dq)
        return NULL;

    dq->front = dq->back = NULL;
    dq->size = 0;
    return dq;
}

void deque_clear(Deque *dq, void (*free_func)(void *)) {
    if (!dq || deque_is_empty(dq))
        return;
    // Freeing the elements and freeing the nodes are two separate concerns:
    // only the former is conditional. Skipping the whole walk when free_func
    // was NULL leaked every Node.
    // (This branch is dead by default -- DEQUE_LIST_IMPL is not defined
    // anywhere, so the chunked implementation above is what compiles.)
    Node *current = dq->front;
    while (current) {
        Node *next = current->next;
        if (free_func)
            free_func(current->data);
        free(current);
        current = next;
    }
    dq->front = dq->back = NULL;
    dq->size = 0;
}

void deque_destroy(Deque *dq, void (*free_func)(void *)) {
    if (!dq)
        return;
    deque_clear(dq, free_func);
    free(dq);
}

int deque_is_empty(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }
    return (dq->size == 0);
}

size_t deque_size(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return 0;
    }
    return dq->size;
}

int deque_insert(Deque *dq, size_t index, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    if (index > dq->size) {
        fprintf(stderr, "Error: Index is out of range\n");
        return -1;
    }

    if (index == 0) {
        return deque_push_front(dq, element);
    } else if (index == dq->size) {
        return deque_push_back(dq, element);
    }

    Node *new_node = (Node *)malloc(sizeof(Node));
    if (!new_node) {
        fprintf(stderr, "Error: Failed to allocate memory for new node\n");
        return -1;
    }

    new_node->data = element;
    new_node->prev = NULL;
    new_node->next = NULL;

    Node *current = dq->front;
    for (size_t i = 0; i < index; i++) {
        current = current->next;
    }

    //'current' is the node that will come after new_node.
    new_node->prev = current->prev;
    new_node->next = current;

    if (current->prev) {
        current->prev->next = new_node;
    } else {
        dq->front = new_node;
    }
    current->prev = new_node;
    dq->size++;

    return 0;
}

void *deque_erase(Deque *dq, size_t index) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (index >= dq->size) {
        fprintf(stderr, "Error: Index out of range.\n");
        return NULL;
    }

    if (index == 0) {
        return deque_pop_front(dq);
    } else if (index == dq->size - 1) {
        return deque_pop_back(dq);
    }

    Node *current = dq->front;
    for (size_t i = 0; i < index; i++) {
        current = current->next;
    }
    if (!current) {
        return NULL;
    }

    void *erased_element = current->data;

    //'current' is the node that will be erased.
    if (current->prev) {
        current->prev->next = current->next;
    } else {
        dq->front = current->next;
    }
    if (current->next) {
        current->next->prev = current->prev;
    } else {
        dq->back = current->prev;
    }
    dq->size--;

    free(current);
    return erased_element;
}

void *deque_at(Deque *dq, size_t index) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (index >= dq->size) {
        fprintf(stderr, "Error: Index is out or range\n");
        return NULL;
    }
    for (Node *current = dq->front; current; current = current->next) {
        if (index == 0) {
            return current->data;
        }
        index--;
    }
    return NULL;
}

void *deque_front(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    return dq->front->data;
}

void *deque_back(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    return dq->back->data;
}

int deque_push_front(Deque *dq, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    Node *new_node = (Node *)malloc(sizeof(Node));

    if (!new_node) {
        fprintf(stderr, "Error: Failed to allocate memory for new node\n");
        return -1;
    }

    new_node->data = element;

    if (dq->size == 0) {
        dq->front = dq->back = new_node;
        new_node->prev = new_node->next = NULL;
    } else {
        new_node->prev = NULL;
        new_node->next = dq->front;
        dq->front->prev = new_node;
        dq->front = new_node;
    }
    dq->size++;
    return 0;
}

void *deque_pop_front(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    Node *front = dq->front;
    void *element = front->data;

    if (dq->size == 1) {
        dq->front = dq->back = NULL;
    } else {
        dq->front = front->next;
        dq->front->prev = NULL;
    }
    free(front);
    dq->size--;

    return element;
}

int deque_push_back(Deque *dq, void *element) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return -1;
    }

    Node *new_node = (Node *)malloc(sizeof(Node));

    if (!new_node) {
        fprintf(stderr, "Error: Failed to allocate memory for new node\n");
        return -1;
    }

    new_node->data = element;

    if (dq->size == 0) {
        dq->front = dq->back = new_node;
        new_node->prev = new_node->next = NULL;
    } else {
        new_node->prev = dq->back;
        new_node->next = NULL;
        dq->back->next = new_node;
        dq->back = new_node;
    }
    dq->size++;

    return 0;
}

void *deque_pop_back(Deque *dq) {
    if (!dq) {
        fprintf(stderr, "Error: Null deque pointer!\n");
        return NULL;
    }

    if (deque_is_empty(dq)) {
        fprintf(stderr, "Error: Deque is empty\n");
        return NULL;
    }

    Node *back = dq->back;
    void *element = back->data;

    if (dq->size == 1) {
        dq->front = dq->back = NULL;
    } else {
        dq->back = back->prev;
        dq->back->next = NULL;
    }
    free(back);

    dq->size--;
    return element;
}

#endif

// ----------------- Stack and Queue ----------------- //
Stack *stack_create(void) {
    Stack *s = (Stack *)malloc(sizeof(Stack));
    if (!s)
        return NULL;
    s->dq = deque_create();
    if (!s->dq) {
        free(s);
        return NULL;
    }
    return s;
}

void stack_destroy(Stack *s, void (*free_func)(void *)) {
    if (!s)
        return;
    deque_destroy(s->dq, free_func);
    free(s);
}

int stack_is_empty(Stack *s) {
    if (!s) {
        fprintf(stderr, "Error: Null stack pointer!\n");
        return -1;
    }

    return deque_is_empty(s->dq);
}

size_t stack_size(Stack *s) {
    if (!s) {
        fprintf(stderr, "Error: Null stack pointer!\n");
        return 0;
    }

    return deque_size(s->dq);
}

void *stack_top(Stack *s) {
    if (!s) {
        fprintf(stderr, "Error: Null stack pointer!\n");
        return NULL;
    }

    return deque_back(s->dq);
}

int stack_push(Stack *s, void *element) {
    if (!s) {
        fprintf(stderr, "Error: Null stack pointer!\n");
        return -1;
    }

    return deque_push_back(s->dq, element);
}

void *stack_pop(Stack *s) {
    if (!s) {
        fprintf(stderr, "Error: Null stack pointer!\n");
        return NULL;
    }

    return deque_pop_back(s->dq);
}

Queue *queue_create(void) {
    Queue *q = (Queue *)malloc(sizeof(Queue));
    if (!q)
        return NULL;
    q->dq = deque_create();
    if (!q->dq) {
        free(q);
        return NULL;
    }
    return q;
}

void queue_destroy(Queue *q, void (*free_func)(void *)) {
    if (!q)
        return;
    deque_destroy(q->dq, free_func);
    free(q);
}

int queue_is_empty(Queue *q) {
    if (!q) {
        fprintf(stderr, "Error: Null queue pointer!\n");
        return -1;
    }

    return deque_is_empty(q->dq);
}

size_t queue_size(Queue *q) {
    if (!q) {
        fprintf(stderr, "Error: Null queue pointer!\n");
        return 0;
    }
    return deque_size(q->dq);
}

void *queue_front(Queue *q) {
    if (!q) {
        fprintf(stderr, "Error: Null queue pointer!\n");
        return NULL;
    }

    return deque_front(q->dq);
}

int queue_push(Queue *q, void *element) {
    if (!q) {
        fprintf(stderr, "Error: Null queue pointer!\n");
        return -1;
    }

    return deque_push_back(q->dq, element);
}

void *queue_pop(Queue *q) {
    if (!q) {
        fprintf(stderr, "Error: Null queue pointer!\n");
        return NULL;
    }

    return deque_pop_front(q->dq);
}

// ----------------- Hash Table ----------------- //
uint32_t default_hash(const char *data) {
    uint32_t h = 0;
    while (*data) {
        h += *data++;
        h += h * 1024;
        h ^= (h / 64);
    }
    h += h * 8;
    h ^= (h / 2028);
    h += h * 32768;
    return h;
}

/*
 * create_htable(capacity):
 * build a new hash table with initial capacity.
 */
HashTable *hash_table_create(size_t capacity) {
    // Every lookup does `% capacity` and hash_table_add divides by it.
    if (capacity == 0)
        return NULL;

    HashTable *htable = (HashTable *)malloc(sizeof(HashTable));
    if (!htable)
        return NULL;

    htable->size = 0;
    htable->capacity = capacity;
    htable->hash = default_hash;
    htable->tab = calloc(capacity, sizeof(Pair *));
    if (!htable->tab) {
        free(htable);
        return NULL;
    }
    return htable;
}

/*
 * hash_table_destroy(htable, free_func):
 * delete the hash table and all its pairs.
 */
void hash_table_destroy(HashTable *htable, void (*free_func)(void *)) {
    if (!htable)
        return;

    hash_table_clear(htable, free_func);
    free(htable->tab);
    free(htable);
}
/*
 * access_htable(htable, key):
 * returns a pointer to the pair containing the given key
 * returns NULL if the key is not present
 */
Pair *hash_table_get(HashTable *htable, char *key) {
    if (!htable || !key)
        return NULL;

    uint32_t hash = htable->hash(key) % htable->capacity;

    for (Pair *current = htable->tab[hash]; current; current = current->next) {
        // strcmp, not memcmp(.., strlen(key)): the stored key may be SHORTER
        // than the lookup key, and memcmp would then read past its allocation.
        if (strcmp(current->key, key) == 0) {
            return current;
        }
    }
    return NULL;
}

/*
 * resize_htable(htable, capacity):
 * resize the hash table to the new capacity
 */
int hash_table_resize(HashTable *htable, size_t new_capacity) {
    if (!htable)
        return -1;

    Pair **new_tab = calloc(new_capacity, sizeof(Pair *));
    if (!new_tab) {
        fprintf(stderr, "Error: Failed to allocate memory for new table\n");
        return -1;
    }

    for (size_t i = 0; i < htable->capacity; ++i) {
        Pair *current = htable->tab[i];
        while (current) {
            Pair *next = current->next;
            uint32_t new_hash = htable->hash(current->key) % new_capacity;
            current->next = new_tab[new_hash];
            new_tab[new_hash] = current;
            current = next;
        }
    }

    free(htable->tab);
    htable->tab = new_tab;
    htable->capacity = new_capacity;

    return 0;
}

/*
 * hash_table_add(htable,key,value):
 * add the pair (key,value) to the hash table
 */
int hash_table_add(HashTable *htable, char *key, void *value,
                   void (*free_func)(void *)) {
    if (!htable || !key)
        return -1;

    if (htable->size * 100 / htable->capacity > 75) {
        if (hash_table_resize(htable, htable->capacity * 2) != 0) {
            return -1;
        }
    }

    uint32_t hash = htable->hash(key) % htable->capacity;

    for (Pair *current = htable->tab[hash]; current; current = current->next) {
        if (strcmp(current->key, key) == 0) {
            // Replacing an existing key. A NULL free_func means the caller
            // owns the values and will free the old one itself.
            if (current->value && free_func)
                free_func(current->value);
            current->value = value;
            return 0;
        }
    }

    Pair *new_pair = (Pair *)malloc(sizeof(Pair));
    if (!new_pair) {
        fprintf(stderr, "Error: Failed to allocate memory for new pair\n");
        return -1;
    }

    size_t klen = strlen(key);
    new_pair->key = (char *)malloc(klen + 1);
    if (!new_pair->key) {
        free(new_pair);
        return -1;
    }
    memcpy(new_pair->key, key, klen + 1);

    new_pair->value = value;
    new_pair->next = htable->tab[hash];
    htable->tab[hash] = new_pair;
    htable->size++;

    return 0;
}

/*
 * hash_table_remove(htable, key):
 * removes the pair containing the given key from the hash table
 */
void *hash_table_remove(HashTable *htable, char *key) {
    if (!htable || !key)
        return NULL;

    uint32_t hash = htable->hash(key) % htable->capacity;
    Pair *current = htable->tab[hash];
    Pair *prev = NULL;

    while (current) {
        if (strcmp(current->key, key) == 0) {
            void *value = current->value;
            if (prev) {
                prev->next = current->next;
            } else {
                htable->tab[hash] = current->next;
            }
            free(current->key);
            free(current); // Optional to free pair
                           // since in hash_table_add we can reuse it
            htable->size--;
            return value;
        }
        prev = current;
        current = current->next;
    }
    return NULL;
}

/*
 * clear_htable(htable):
 * delete all pairs in the table
 */
// Iterative: recursing over the collision chain made stack depth proportional
// to chain length, which an adversarial key set could blow.
static void clear_pair(Pair *pair, void (*free_func)(void *)) {
    while (pair) {
        Pair *next = pair->next;
        if (free_func)
            free_func(pair->value);
        free(pair->key);
        free(pair);
        pair = next;
    }
}

/*
 * hash_table_clear(htable, free_func):
 * delete all pairs in the table
 */
void hash_table_clear(HashTable *htable, void (*free_func)(void *)) {
    if (!htable)
        return;

    for (size_t i = 0; i < htable->capacity; ++i) {
        if (htable->tab[i]) {
            clear_pair(htable->tab[i], free_func);
            htable->tab[i] = NULL;
        }
    }
    htable->size = 0;
}

// ----------------- Vector ----------------- //

#ifndef VEC_DEBUG
#define VEC_DEBUG 0
#endif

Vector *vector_create(size_t initial_capacity) {
    if (initial_capacity == 0)
        initial_capacity = 4;

    Vector *v = (Vector *)malloc(sizeof(Vector));
    if (!v)
        return NULL;

    v->count = 0;
    v->capacity = initial_capacity;
    v->items = (void **)malloc(sizeof(void *) * initial_capacity);
    if (!v->items) {
        free(v);
        return NULL;
    }
    return v;
}

bool vector_push(Vector *v, void *item) {
    if (!v)
        return false;
    if (v->count >= v->capacity) {
        size_t newcap = (v->capacity == 0) ? 4 : (v->capacity * 2);
        void **tmp = (void **)realloc(v->items, newcap * sizeof(void *));
        if (!tmp)
            return false;
        v->items = tmp;
        v->capacity = newcap;
    }
    v->items[v->count++] = item;
    return true;
}

void vector_clear(Vector *v, void (*free_elem)(void *)) {
    if (!v)
        return;

    if (free_elem) {
        for (size_t i = 0; i < v->count; i++) {
            if (v->items[i])
                free_elem(v->items[i]);
        }
    } else {
#if VEC_DEBUG
        fprintf(stderr,
                "[vec] clear: free_elem=NULL, not freeing %d elements\n",
                v->count);
#endif
    }

    v->count = 0;
}

void vector_destroy(Vector *v, void (*free_elem)(void *)) {
    if (!v)
        return;

    if (free_elem) {
        for (size_t i = 0; i < v->count; i++) {
            if (v->items[i])
                free_elem(v->items[i]);
        }
    } else {
#if VEC_DEBUG
        fprintf(stderr,
                "[vec] destroy: free_elem=NULL, not freeing %d elements\n",
                v->count);
#endif
    }

    free(v->items);
    free(v);
}

// ----------------- String utilities ----------------- //
Vector *tokenize_string(const char *str, const char *delims) {
    if (!str || !delims) {
        fprintf(stderr, "Error: Null string or delimiters pointer!\n");
        return NULL;
    }
    Vector *wa = vector_create(8);
    if (!wa)
        return NULL;

    char *str_copy = strdup(str);
    if (!str_copy) {
        fprintf(stderr, "Error: Failed to allocate memory for string copy\n");
        vector_destroy(wa, NULL);
        return NULL;
    }

    // One strtok scan. Calling strtok(str_copy, ...) a second time restarted
    // the scan over a buffer the first call had already written a '\0' into,
    // which silently truncated the input.
    for (char *tok = strtok(str_copy, delims); tok;
         tok = strtok(NULL, delims)) {
        char *word = strdup(tok);
        if (!word) {
            fprintf(stderr, "Error: Failed to allocate memory for token\n");
            free(str_copy);
            vector_destroy(wa, free);
            return NULL;
        }
        if (!vector_push(wa, word)) {
            fprintf(stderr, "Error: Failed to push token to WordArray\n");
            free(word);
            free(str_copy);
            vector_destroy(wa, free);
            return NULL;
        }
    }

    free(str_copy);
    return wa;
}

// ----------------- File reading ----------------- //
char *read_file(const char *file_path) {
    if (!file_path)
        return NULL;

    FILE *fp = fopen(file_path, "rb");
    if (!fp) {
        fprintf(stderr, "Error: Failed to open file: \"%s\".\n", file_path);
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fprintf(stderr, "Error: Failed to seek in \"%s\".\n", file_path);
        fclose(fp);
        return NULL;
    }

    // ftell returns a signed long; assigning -1 straight into a size_t used to
    // turn a seek failure into a SIZE_MAX allocation request.
    long sz = ftell(fp);
    if (sz < 0) {
        fprintf(stderr, "Error: Failed to size \"%s\".\n", file_path);
        fclose(fp);
        return NULL;
    }
    rewind(fp);

    size_t buffer_size = (size_t)sz;
    char *buffer = (char *)malloc(buffer_size + 1);
    if (!buffer) {
        fprintf(stderr, "Error: Failed to allocate buffer to read \"%s\".\n",
                file_path);
        fclose(fp);
        return NULL;
    }

    size_t bytes_read = fread(buffer, sizeof(char), buffer_size, fp);
    if (bytes_read < buffer_size) {
        fprintf(stderr, "Error: Short read on \"%s\" (%zu of %zu bytes).\n",
                file_path, bytes_read, buffer_size);
        free(buffer);
        fclose(fp);
        return NULL;
    }
    buffer[bytes_read] = '\0';

    fclose(fp);
    return buffer;
}
