import sys
import gi

#gi.require_version("GLib", "2.0")
gi.require_version('Wp', '0.4')

from gi.repository import GLib, Wp, GObject

class AudioBackend(GObject.Object):
    core = None
    obj_man = None
    registry : Wp.Iterator = None

    nodes = {}

    devices = {}

    streams = {}

    routers = {}

    connections : dict[str, str] = {}

    __gsignals__ = {
        "ready": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            ()
        ),
        "node-added": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            (str,)
        ),
        "node-removed": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            (str,)
        ),
        "volume-changed": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            (str, float)
        ),
        "mute-changed": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            (str, float)
        ),
        "default-output-changed": (
            GObject.SignalFlags.RUN_FIRST,
            None,
            (str,)
        )
    }


    def start(self):
        print("Starting WirePlumber API...")
        self._initialize_wireplumber()

    def _initialize_wireplumber(self):
        Wp.init(Wp.InitFlags.ALL)

        # self.loop = GLib.MainLoop()
        # self.loop.run()

        self.core = Wp.Core.new(GLib.MainContext.default(), None)
        self.core.connect_data("disconnected", self.on_wireplumber_api_disconnected, None, 0)

        if not self.core.connect():
            print("Failed to connect to the PipeWire server.")
            sys.exit(1)

        print("Connected to PipeWire via WirePlumber API!")

        self.obj_man = Wp.ObjectManager.new()

        #interest = Wp.ObjectInterest.new(core.get_type())
        interest = Wp.ObjectInterest.new_type(Wp.Node)

        # Register object manager interest
        self.obj_man.add_interest_full(interest)
        # Connect object manager 'installed' signal to 'on_obj_man_installed' function
        self.obj_man.connect("installed", self.on_obj_man_installed, interest)
        # Install the configured object manager on to the core

        self.core.install_object_manager(self.obj_man)




    def on_wireplumber_api_disconnected(self):
        print("Disconnected from PipeWire daemon.")
        sys.exit(1)


    def on_obj_man_installed(self, res, interest):
        print("Global registry features loaded successfully!")
        self.registry = self.obj_man.new_filtered_iterator_full(interest)

        self._update_node_cache(self.registry)

        self.emit("ready")
        print("WirePlumber API is ready.")

    def stop(self):
        print("Stopping WirePlumber API...")
        sys.exit(0)

    ## Helpers
    def _update_node_cache(self, registry : Wp.Iterator):

        node_array = []
        registry.foreach(lambda node: node_array.append(node))

        print(f"Node count: {len(node_array)}\n")

        print("Nodes:")
        for node in node_array:
            self._add_node_to_cache(node)
            node.activate(
                node.get_supported_features(),
                None,
                self._on_node_activated,
                None
            )

        print("Node cache updated.")

    def _on_node_activated(self, node, b, c):
        print(f"{node}\n{b}\n{c}")

        result = None
        node.activate_finish(b)

        if node:
            node.get_param_info()
            params = node.enum_params_sync("Props")

            print("Params: " + params)


            exit(0)
            return

    def _add_node_to_cache(self, node, is_router = False) -> dict:
        result = {}

        # Structure Reference
        # {
            #name : "",
            #description : "",
            #type : physical OR virtual OR stream,
            #direction: out OR in
            #serial :
            #
            #
        # }

        props = node.get_global_properties()
        type = None
        direction = None
        _class = str(props.get("media.class")).split("/")
        _virtual = bool(props.get("node.virtual"))

        match _class[0]:
            case "Audio":
                type = "router" if is_router else "virtual" if _virtual else "physical"
                direction = "in" if _class[1] == "Source" else "out"
            case "Stream":
                if _class[2] != "Audio":
                    return

                type = "stream"
                direction = "in" if _class[1] == "Input" else "out"
            case _:
                return


        name = props.get("node.name")

        node_object = {
            "name" : name,
            "description" : props.get("node.description"),
            "type" : type,
            "direction" : direction,
            "serial" : props.get("device.serial"),
            "node" : node,
        }

        self.nodes[name] = node_object

        match type:
            case "router":
                self.routers[name] = node_object
            case "stream":
                self.streams[name] = node_object
            case _:
                self.devices[name] = node_object

    def get_node(self, node_name) -> dict:
        node = self.nodes.get(node_name)
        return node

    ## Functionality

    def set_node_volume(self, node_name, value):
        if value > 1.0 or value < 0.0:
            print("Volume cannot be set " + "above 1.0" if value > 1.0 else "below 0.0")
            return

        if self.nodes.get(node_name):
            self.nodes[node_name]["node"].set_param("volume", value)

    def get_node_volume(self, node_name) -> float:
        node = self.nodes.get(node_name)


        if node:
            node = node.get("node")
            params = node.enum_params_sync("Props")

            print(params)

            print(node.get_param("volume"))


            exit(0)
            return



    ## Need the above two functions but for applications and routers...

    def create_routing_device(self, node_name):
        self.routers[node_name] = "Placeholder for Actual Device..."
        pass

    def delete_routing_device(self, node_name):
        pass