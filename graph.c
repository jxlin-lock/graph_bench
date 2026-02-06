/**
 * peterson_lock_bitpacked_bfs.c
 *
 * This version combines two features:
 * 1. A Peterson's 2-thread lock and a custom software barrier
 * (as provided by the user).
 * 2. A bit-packed graph matrix loaded at a specific
 * memory offset from a base pointer.
 *
 * 1. Run the Python script first:
 * python generate_graph.py
 *
 * 2. Compile this C file:
 * gcc peterson_lock_bitpacked_bfs.c -o peterson_bitpacked_bfs -lpthread
 *
 * 3. Run the C benchmark:
 * ./peterson_bitpacked_bfs
 */

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdbool.h>
#include <sys/time.h>
#include <stdint.h>     // For uint32_t, uintptr_t
#include <string.h>     // For memset

// --- 1. Configuration (Loaded from Python) ---
#include "graph_config.h" 
// (This requires NUM_THREADS == 2)

// --- 2. Peterson's Lock Globals ---
volatile _Bool flag[2] = {0, 0};
volatile int turn = 0;

// --- 3. Corrected Peterson's Lock Implementation ---
void peterson_lock(int self) {
    int other = 1 - self;
    flag[self] = 1;
    __sync_synchronize(); 
    turn = other;
    __sync_synchronize(); 
    while (flag[other] && turn == other) { /* busy wait */ }
}

void peterson_unlock(int self) {
    flag[self] = 0;
    __sync_synchronize();
}


// --- 4. Shared Global Data ---
// --- MODIFICATION: Replaced static graph array ---
// bool graph[NUM_VERTICES][NUM_VERTICES];
//
// With a pointer for our bit-packed matrix
uint32_t* graph_ptr = NULL;
// This holds the start of the allocated block, for free()
void* shared_mem_buffer = NULL; 

int visited[NUM_VERTICES];
int distance[NUM_VERTICES];
int frontier1[NUM_VERTICES];
int frontier2[NUM_VERTICES];
int frontier1_size = 0;
int frontier2_size = 0;
int* current_frontier;
int* next_frontier;
int* current_frontier_size_ptr;
int* next_frontier_size_ptr;

// Custom software barrier flags (from user)
volatile int barrier_1[2] = {0, 0};
volatile int barrier_2[2] = {0, 0};
bool processingComplete = false;

// --- 5. Partitioning Structs and ThreadData ---
typedef struct {
    int start_row;
    int end_row;
} GraphPartition;

typedef struct {
    int threadId;
    GraphPartition partition;
} ThreadData;


// --- 6. Bit-Packed Graph Helper Functions ---

// Helper to get the 1D bit position
static inline size_t get_bit_pos(int r, int c) {
    return (r * NUM_VERTICES) + c;
}

// Helper to get the index into the uint32_t array
static inline size_t get_word_index(int r, int c) {
    return get_bit_pos(r, c) / 32;
}

// Helper to get the bit index *within* a 32-bit word
static inline size_t get_bit_index(int r, int c) {
    return get_bit_pos(r, c) % 32;
}

/**
 * @brief Sets an edge (r, c) in the bit-packed matrix.
 */
void set_edge(int r, int c) {
    size_t word = get_word_index(r, c);
    size_t bit = get_bit_index(r, c);
    graph_ptr[word] |= (1 << bit);
}

/**
 * @brief Checks if an edge (r, c) exists in the bit-packed matrix.
 */
bool is_edge(int r, int c) {
    size_t word = get_word_index(r, c);
    size_t bit = get_bit_index(r, c);
    return (graph_ptr[word] & (1 << bit)) != 0;
}


// --- 7. Data Loading Functions ---

void initGlobalData() {
    // Only init visited/distance. Graph is inited in loadGraph
    for (int i = 0; i < NUM_VERTICES; i++) {
        visited[i] = 0;
        distance[i] = -1;
    }
}

/**
 * @brief Allocates the bit-packed graph and loads from edgelist.
 */
void loadGraph(const char* filename) {
    printf("Loading graph from %s...\n", filename);
    
    // 1. Calculate memory needed for the bit-packed graph
    size_t total_bits = NUM_VERTICES * NUM_VERTICES;
    size_t total_words = (total_bits + 31) / 32; // Ceiling division
    size_t graph_bytes_needed = total_words * sizeof(uint32_t);
    
    // 2. Allocate the "shared memory" buffer
    size_t total_alloc_size = 0x8400 + graph_bytes_needed;
    
    // calloc initializes the memory to all zeros (no edges)
    shared_mem_buffer = calloc(1, total_alloc_size); 
    if (shared_mem_buffer == NULL) {
        perror("Failed to allocate shared memory buffer");
        exit(1);
    }
    
    // 3. Set the 'graph_ptr' to the requested offset
    uintptr_t shared_base_addr = (uintptr_t)shared_mem_buffer;
    // Using + for offset. | (OR) only works if lower bits are 0.
    graph_ptr = (uint32_t*)(shared_base_addr + 0x8400); 

    printf("Allocated %.2f KB for bit-packed graph at offset 0x8400.\n",
           graph_bytes_needed / 1024.0);
           
    // 4. Init the other global arrays
    initGlobalData();
    
    // 5. Load edges from file
    FILE* f = fopen(filename, "r");
    if (f == NULL) { perror("Error opening graph file"); exit(1); }

    int src, dest, edgeCount = 0;
    while (fscanf(f, "%d %d", &src, &dest) == 2) {
        if (src < NUM_VERTICES && dest < NUM_VERTICES) {
            // Set the edge in both directions
            set_edge(src, dest);
            set_edge(dest, src);
            edgeCount++;
        }
    }
    fclose(f);
    printf("Loaded graph with %d edges.\n", edgeCount);
}

void loadPartitions(const char* filename, ThreadData thread_data_array[]) {
    // (This function is unchanged)
    printf("Loading partitions from %s...\n", filename);
    FILE* f = fopen(filename, "r");
    if (f == NULL) { perror("Error opening partitions file"); exit(1); }
    int id, start, end;
    for (int i = 0; i < NUM_THREADS; i++) {
        if (fscanf(f, "%d %d %d", &id, &start, &end) != 3) {
            fprintf(stderr, "Error reading partition for thread %d\n", i);
            exit(1);
        }
        thread_data_array[id].threadId = id;
        thread_data_array[id].partition.start_row = start;
        thread_data_array[id].partition.end_row = end;
    }
    fclose(f);
    printf("Loaded %d partitions.\n", NUM_THREADS);
}


// --- 8. The Cooperative Thread Worker Function ---
void* processGraph(void* arg) {
    ThreadData* data = (ThreadData*)arg;
    
    int partition_start = data->partition.start_row;
    int partition_end = data->partition.end_row;

    if (data->threadId == 0) {
        printf("Thread 0: Started. Responsible for vertices %d to %d (and serial tasks)\n", 
               partition_start, partition_end - 1);
    } else {
        printf("Thread %d: Started. Responsible for vertices %d to %d\n", 
               data->threadId, partition_start, partition_end - 1);
    }

    int iteration = 0;
    while (true) {
        iteration++;
        
        // --- A: Parallel Processing ---
        for (int i = 0; i < *current_frontier_size_ptr; i++) {
            int nodeToVisit = current_frontier[i];
            
            if (nodeToVisit >= partition_start && nodeToVisit < partition_end) {
                int current_dist = distance[nodeToVisit];
                
                for (int neighbor = 0; neighbor < NUM_VERTICES; neighbor++) {
                    
                    // --- MODIFICATION: Check the bit-packed matrix ---
                    if (is_edge(nodeToVisit, neighbor)) {
                        
                        peterson_lock(data->threadId);
                        
                        // --- START CRITICAL SECTION ---
                        if (!visited[neighbor]) {
                            visited[neighbor] = 1;
                            distance[neighbor] = current_dist + 1;
                            next_frontier[*next_frontier_size_ptr] = neighbor;
                            (*next_frontier_size_ptr)++;
                        }
                        // --- END CRITICAL SECTION ---
                        
                        peterson_unlock(data->threadId);
                    }
                }
            }
        }
        
        // --- B: First Barrier ---
        barrier_1[data->threadId]++;
        __sync_synchronize();
        while (barrier_1[0] != barrier_1[1]) { /* busy wait */ }
    
        // --- C: Serial Section (Done by Thread 0) ---
        if (data->threadId == 0) {
            if (*next_frontier_size_ptr == 0) {
                processingComplete = true;
            } else {
                int* temp_ptr = current_frontier;
                current_frontier = next_frontier;
                next_frontier = temp_ptr;
                int* temp_size_ptr = current_frontier_size_ptr;
                current_frontier_size_ptr = next_frontier_size_ptr;
                next_frontier_size_ptr = temp_size_ptr;
                *next_frontier_size_ptr = 0;
            }
        }
                printf("Thread 0: Completed iteration %d, next frontier size: %d\n", iteration, *next_frontier_size_ptr);
        // --- D: Second Barrier ---
        barrier_2[data->threadId]++;
        __sync_synchronize();
        while (barrier_2[0] != barrier_2[1]) { /* busy wait */ }

        // --- E: Exit Check (Done by All) ---
        if (processingComplete) {
            break;
        }
    }
    
    printf("Thread %d: Processing complete. Exiting.\n", data->threadId);
    return NULL;
}


// --- 9. Main Function ---
int main() {
    if (NUM_THREADS != 2) {
        fprintf(stderr, "Error: This program is hard-coded "
                "for Peterson's lock, which only supports 2 threads.\n");
        return 1;
    }
    
    struct timeval start_time, end_time;

    pthread_t threads[NUM_THREADS];
    ThreadData threadData[NUM_THREADS];
    
    // This now allocates graph_ptr at the offset
    loadGraph("graph.edgelist"); 
    loadPartitions("partitions.txt", threadData);

    current_frontier = frontier1;
    next_frontier = frontier2;
    current_frontier_size_ptr = &frontier1_size;
    next_frontier_size_ptr = &frontier2_size;

    int startNode = 0;
    visited[startNode] = 1;
    distance[startNode] = 0;
    current_frontier[0] = startNode;
    *current_frontier_size_ptr = 1;

    printf("Starting Parallel BFS from node %d...\n", startNode);

    gettimeofday(&start_time, NULL);

    for (int i = 0; i < NUM_THREADS; ++i) {
        pthread_create(&threads[i], NULL, processGraph, (void*)&threadData[i]);
    }

    for (int i = 0; i < NUM_THREADS; ++i) {
        pthread_join(threads[i], NULL);
    }

    gettimeofday(&end_time, NULL);
    printf("...Parallel BFS complete.\n\n");

    // ... (Timer and result printing) ...
    long seconds = end_time.tv_sec - start_time.tv_sec;
    long micros = ((seconds * 1000000) + end_time.tv_usec) - (start_time.tv_usec);
    printf("==================================\n");
    printf("Total BFS Time: %ld microseconds\n", micros);
    printf("==================================\n\n");

    printf("BFS Results (Distance from node %d):\n", startNode);
    int visitedCount = 0;
    for (int i = 0; i < NUM_VERTICES; ++i) {
        if (visited[i] != 0) {
            visitedCount++;
        }
    }
    printf("Total nodes visited: %d / %d\n", visitedCount, NUM_VERTICES);

    // --- MODIFICATION: Free the allocated buffer ---
    if (shared_mem_buffer != NULL) {
        free(shared_mem_buffer);
    }

    return 0;
}