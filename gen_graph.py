import networkx as nx
import matplotlib.pyplot as plt
import random

# --- Configuration ---
# NOTE: Set to 10000 for the C benchmark.
# Set to 100 or less for a meaningful visualization.
NUM_VERTICES = 100
NUM_THREADS = 2

# Set to a high value for a "hairball" graph
# VISUALIZE_MAX_NODES = 100 
VISUALIZE_MAX_NODES = 100 

INTERNAL_DENSITY = 0.08  # Denser for visualization
EXTERNAL_DENSITY = 0.001 # Very sparse between clusters

# --- Output Filenames ---
CONFIG_H_FILE = "graph_config.h"
EDGELIST_FILE = "graph.edgelist"
PARTITIONS_FILE = "partitions.txt"

def generate_clustered_graph(V, internal_density, external_density):
    """
    Generates a NetworkX graph with two clusters.
    """
    if V % 2 != 0:
        print(f"Warning: Vertices must be even. Using {V-1}")
        V -= 1
        
    G = nx.Graph()
    G.add_nodes_from(range(V))
    
    cluster_size = V // 2
    edge_count = 0
    
    for i in range(V):
        for j in range(i + 1, V):
            i_in_cluster1 = (i < cluster_size)
            j_in_cluster1 = (j < cluster_size)
            
            prob = random.random()
            
            if i_in_cluster1 == j_in_cluster1:
                # Same cluster
                if prob < internal_density:
                    G.add_edge(i, j)
                    edge_count += 1
            else:
                # Different clusters
                if prob < external_density:
                    G.add_edge(i, j)
                    edge_count += 1
                    
    print(f"Generated graph with {V} nodes and {edge_count} edges.")
    return G

def save_config_header(filename, V, T):
    """
    Saves the config file for the C program.
    """
    with open(filename, 'w') as f:
        f.write(f"#define NUM_VERTICES {V}\n")
        f.write(f"#define NUM_THREADS {T}\n")
    print(f"Saved config to {filename}")

def save_graph_to_edgelist(filename, G):
    """
    Saves the graph as a simple edgelist: 'src dest'
    """
    with open(filename, 'w') as f:
        for u, v in G.edges():
            f.write(f"{u} {v}\n")
    print(f"Saved graph edgelist to {filename}")

def save_partitions(filename, num_threads, total_vertices):
    """
    Saves the partition data for the C program.
    """
    with open(filename, 'w') as f:
        v_per_thread = total_vertices // num_threads
        for i in range(num_threads):
            start = i * v_per_thread
            # Assign remainder to the last thread
            end = (i + 1) * v_per_thread if i != num_threads - 1 else total_vertices
            f.write(f"{i} {start} {end}\n") # Format: thread_id start_row end_row
    print(f"Saved partitions to {filename}")

def visualize_graph(G):
    """
    Visualizes the graph, coloring the two clusters.
    """
    if G.number_of_nodes() > VISUALIZE_MAX_NODES:
        print(f"Skipping visualization: Graph has {G.number_of_nodes()} nodes "
              f"(> {VISUALIZE_MAX_NODES}).")
        return

    print("Visualizing graph (this may take a moment)...")
    cluster_size = G.number_of_nodes() // 2
    
    # Assign colors based on cluster
    color_map = []
    for node in G:
        if node < cluster_size:
            color_map.append('blue') # Cluster 1
        else:
            color_map.append('red')  # Cluster 2
            
    # Use a spring layout to try and separate clusters
    pos = nx.spring_layout(G, k=0.15, iterations=20, seed=42)
    
    plt.figure(figsize=(10, 10))
    nx.draw(G, pos, node_color=color_map, with_labels=False, node_size=50, 
            edge_color='#AAAAAA', width=0.5)
    plt.title(f"Clustered Graph Visualization (N={G.number_of_nodes()})")
    plt.show()

def main():
    random.seed()
    
    # 1. Generate Graph
    G = generate_clustered_graph(NUM_VERTICES, INTERNAL_DENSITY, EXTERNAL_DENSITY)
    
    # 2. Save C Program Files
    save_config_header(CONFIG_H_FILE, NUM_VERTICES, NUM_THREADS)
    save_graph_to_edgelist(EDGELIST_FILE, G)
    save_partitions(PARTITIONS_FILE, NUM_THREADS, NUM_VERTICES)
    
    # 3. Visualize
    visualize_graph(G)

if __name__ == "__main__":
    main()