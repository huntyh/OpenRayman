// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/vulkan_device.h>

#if OPENRAYMAN_VULKAN
#define VK_NO_PROTOTYPES
#include <renderer/vulkan_surface.h>
#include <renderer/gamescope.h>
#include <renderer/screen_colours.h>
#include <renderer/vulkan_level_uniforms.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

#include "browser_frag.h"
#include "fullscreen_vert.h"
#include "hdr_output_frag.h"
#include "image_frag.h"
#include "image_vert.h"
#include "level_frag.h"
#include "level_vert.h"
#include "profiler_frag.h"
#include "quad_vert.h"
#include "tone_map_frag.h"

namespace openrayman
{
	namespace
	{
		// Declare and load from the same lists, with SDL supplying the only loader symbol.
#define VK_GLOBALS(X) \
		X(EnumerateInstanceVersion) X(EnumerateInstanceLayerProperties) X(EnumerateInstanceExtensionProperties) X(CreateInstance)
#define VK_INSTANCES(X) \
		X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) \
		X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
		X(GetPhysicalDeviceImageFormatProperties) X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(GetPhysicalDeviceFormatProperties) X(GetPhysicalDeviceMemoryProperties) \
		X(EnumerateDeviceExtensionProperties) X(CreateDevice) X(GetDeviceProcAddr)
#define VK_DEVICES(X) \
		X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle) X(CreateSwapchainKHR) \
		X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR) \
		X(QueueSubmit) X(CreateSemaphore) X(DestroySemaphore) X(CreateFence) \
		X(DestroyFence) X(ResetFences) X(WaitForFences) X(CreateCommandPool) \
		X(DestroyCommandPool) X(AllocateCommandBuffers) X(ResetCommandPool) X(BeginCommandBuffer) \
		X(EndCommandBuffer) X(CreateImageView) X(DestroyImageView) X(CreateFramebuffer) \
		X(DestroyFramebuffer) X(CreateRenderPass) X(DestroyRenderPass) X(CreateImage) \
		X(DestroyImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) \
		X(BindImageMemory) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) \
		X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(FlushMappedMemoryRanges) \
		X(InvalidateMappedMemoryRanges) X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) \
		X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateDescriptorPool) \
		X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(FreeDescriptorSets) X(UpdateDescriptorSets) \
		X(CreateSampler) X(DestroySampler) X(CreateGraphicsPipelines) X(DestroyPipeline) \
		X(CmdPipelineBarrier) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdClearAttachments) \
		X(CmdSetViewport) X(CmdSetScissor) X(CmdBindPipeline) X(CmdBindDescriptorSets) \
		X(CmdPushConstants) X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDrawIndexed) X(CmdDraw) X(CmdCopyBufferToImage) \
		X(CmdCopyImageToBuffer) X(CmdCopyImage) X(CmdBlitImage) \
		X(CreateQueryPool) X(DestroyQueryPool) X(GetQueryPoolResults) X(CmdResetQueryPool) X(CmdWriteTimestamp)
		template<class T>
		T vk_info(VkStructureType type)
		{
			T result{};
			result.sType = type;
			return result;
		}

		// Once the GPU has lost the device, waits on it may never return (user, 2026-11-25: the switch
		// to OpenGL hung). Destroying objects is still allowed, so teardown skips the waits.
		bool device_lost = false;

		void check(VkResult result, const char* operation)
		{
			if(result == VK_ERROR_DEVICE_LOST) device_lost = true;
			if(result != VK_SUCCESS)
				throw render_device_error(std::format("{} (VkResult {})", operation, int(result)));
		}

		template<class T, class Call>
		std::vector<T> enumerate(Call call)
		{
			for(;;)
			{
				std::uint32_t count = 0;
				check(call(&count, nullptr), "Vulkan enumeration count");
				std::vector<T> values(count);
				if(count == 0) return values;
				const VkResult result = call(&count, values.data());
				if(result == VK_INCOMPLETE) continue;
				check(result, "Vulkan enumeration");
				values.resize(count);
				return values;
			}
		}

		template<class T>
		T entry(PFN_vkVoidFunction pointer, const char* name)
		{
			if(!pointer)
				throw render_device_error(std::format("Vulkan entry point {} unavailable", name));
			return reinterpret_cast<T>(pointer);
		}

		struct dispatch
		{
			PFN_vkGetInstanceProcAddr get_proc = nullptr;
#define VK_FIELD(name) PFN_vk##name name = nullptr;
			VK_GLOBALS(VK_FIELD)
			VK_INSTANCES(VK_FIELD)
			VK_DEVICES(VK_FIELD)
#undef VK_FIELD

			void load_global()
			{
				get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
				if(!get_proc)
					throw render_device_error("SDL returned no Vulkan loader entry point");
#define VK_LOAD(name) name = entry<PFN_vk##name>(get_proc(nullptr, "vk" #name), "vk" #name);
				VK_GLOBALS(VK_LOAD)
#undef VK_LOAD
			}
			void load_instance(VkInstance instance)
			{
#define VK_LOAD(name) name = entry<PFN_vk##name>(get_proc(instance, "vk" #name), "vk" #name);
				VK_INSTANCES(VK_LOAD)
#undef VK_LOAD
			}
			void load_device(VkDevice device)
			{
#define VK_LOAD(name) name = entry<PFN_vk##name>(GetDeviceProcAddr(device, "vk" #name), "vk" #name);
				VK_DEVICES(VK_LOAD)
#undef VK_LOAD
			}
		};
#undef VK_GLOBALS
#undef VK_INSTANCES
#undef VK_DEVICES

		VKAPI_ATTR VkBool32 VKAPI_CALL validation_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
			VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
		{
			const auto priority = severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? SDL_LOG_PRIORITY_ERROR
				: severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? SDL_LOG_PRIORITY_WARN : SDL_LOG_PRIORITY_INFO;
			SDL_LogMessage(SDL_LOG_CATEGORY_RENDER, priority, "Vulkan validation: %s", data->pMessage);
			return VK_FALSE;
		}

		VkSamplerAddressMode addressing(texture_wrap wrap)
		{
			switch(wrap)
			{
				case texture_wrap::repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
				case texture_wrap::mirrored_repeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
				default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			}
		}

		struct draw_parameters
		{
			std::array<float, 4> rect{};
			std::array<float, 2> extent{};
		};
		static_assert(offsetof(draw_parameters, extent) == 16 && sizeof(draw_parameters) == 24);

		// hdr_output.frag's own use of the push constants.
		struct output_parameters
		{
			std::array<float, 4> levels{};
			std::array<std::array<float, 4>, 3> colours{}; // columns
		};
		static_assert(sizeof(output_parameters) == 64); // Vulkan promises at least 128 bytes

		constexpr auto draw_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
		constexpr auto hdr_format = VK_FORMAT_R16G16B16A16_SFLOAT;
		constexpr VkImageUsageFlags hdr_resolved_usage =
			VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
		constexpr auto colour_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		constexpr auto colour_access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	}

	struct vulkan_device::state
	{
		struct descriptor_set
		{
			VkDescriptorPool pool{};
			VkDescriptorSet handle{};
		};
		struct buffer
		{
			VkBuffer handle{};
			VkDeviceMemory memory{};
			void* mapped{};
			VkDeviceSize size{};
			bool coherent{};
			descriptor_set uniforms;
		};
		struct image
		{
			VkImage handle{};
			VkDeviceMemory memory{};
			VkImageView view{};
		};
		struct texture
		{
			image pixels;
			VkSampler sampler{};
			descriptor_set descriptor;
			texture_sampler sampling;
			std::uint32_t levels{};
			std::uint64_t upload_batch{};
		};
		struct texture_upload
		{
			VkImage image{};
			VkBuffer staging{};
			std::vector<VkBufferImageCopy> copies;
		};
		struct upload_storage
		{
			std::vector<buffer> staging;
			std::vector<texture> retired;
		};
		struct slice
		{
			VkBuffer handle{};
			VkDeviceSize offset{};
		};
		struct vertex_override
		{
			slice data;
			std::size_t byte_offset{};
		};
		struct frame
		{
			VkCommandPool pool{};
			VkCommandBuffer command{};
			VkSemaphore acquired{};
			VkFence complete{};
			VkCommandBuffer prepare{};
			VkQueryPool timestamps{};
			bool timestamps_written{}, timestamps_pending{};
			upload_storage uploads;
			std::vector<buffer> arena;
			std::size_t chunk{};
			VkDeviceSize offset{};
			std::map<std::uint32_t, slice> vertices, indices;
			std::vector<buffer> retired_buffers;
			std::vector<VkPipeline> retired_pipelines;
			vertex_override overridden_vertices;
			slice view_slice;
			level_view_uniforms view_snapshot;
			std::uint32_t overridden_buffer{};
			std::vector<texture> retired;
		};
		struct swap_image
		{
			VkImage present_image{};
			VkImageView present_view{};
			image intermediate, depth, msaa_colour, msaa_depth;
			texture composed; // HDR output: samples `intermediate`, whose image it doesn't own
			VkFramebuffer output_framebuffer{};
			VkFramebuffer framebuffer{}, msaa_framebuffer{};
			texture hdr_colour;
			image hdr_msaa_colour, hdr_depth;
			VkFramebuffer hdr_framebuffer{};
			VkSemaphore rendered{};
		};
		struct layout
		{
			std::uint32_t buffer{};
			std::uint32_t stride{};
			std::vector<VkVertexInputAttributeDescription> attributes;
		};
		struct pipeline
		{
			pipeline_desc desc;
			std::array<VkPipeline, 4> handles{};
			VkPipeline hdr_handle{};
		};

		dispatch vk;
		SDL_Window* window{};
		bool library_loaded{};
		VkInstance instance{};
		VkDebugUtilsMessengerEXT messenger{};
		VkSurfaceKHR surface{};
		VkPhysicalDevice physical{};
		VkPhysicalDeviceMemoryProperties memory{};
		float anisotropy = 1.0f;
		VkDeviceSize uniform_alignment{};
		VkDevice device{};
		std::uint32_t graphics_family{}, present_family{};
		VkQueue graphics{}, present_queue{};

		std::array<frame, 2> frames;
		std::size_t next_frame{};
		frame* current{};
		std::uint32_t timestamp_bits{};
		float timestamp_period{};
		std::chrono::nanoseconds gpu_time{};
		bool timing{};
		upload_storage pending_uploads;
		std::vector<texture_upload> texture_uploads;
		std::uint64_t upload_batch = 1;
		VkDeviceSize upload_offset{};

		VkSwapchainKHR swapchain{};
		VkExtent2D extent{};
		drawable_extent window_size{};
		VkFormat target_format = VK_FORMAT_UNDEFINED, depth_format = VK_FORMAT_UNDEFINED;
		VkRenderPass render_pass{}, msaa_pass{};
		VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
		int requested_samples{};
		bool scene_active{};
		bool hdr_env{}, hdr_requested{}, hdr_active{}, hdr_ready{}; // hdr_ready: this frame's float image is in attachment layout
		int hdr_sample_request = -1;
		VkRenderPass hdr_pass{};
		VkSampleCountFlagBits hdr_samples = VK_SAMPLE_COUNT_1_BIT;
		VkPipeline tone_map_pipeline{};
		VkShaderModule fullscreen_shader{}, tone_map_shader{};
		// Real HDR output: the whole frame is composed in `intermediate` (float, 1 is the menus' white)
		// and hdr_output.frag encodes it into the swapchain image at present.
		bool colour_spaces{}; // VK_EXT_swapchain_colorspace is on
		enum class output_colours { screen, p3, exact };
		output_colours colours{}; // OPENRAYMAN_HDR_COLOURS: p3, or exact for the defined sRGB colours
		void* output_screen{}; // the screen output_matrix was made for
		std::array<std::array<float, 4>, 3> output_matrix{}; // columns; the fourth is that primary's part of white's brightness
		float output_strength = 1.0f; // Options: HDR colours
		bool output_matrix_ready{};
		Uint64 output_retry_at{}; // when to ask again after no answer
		void read_output_colours();
		bool output_env{}, output_forced{}, output_waiting{}, output_wanted{}, output_failed{}, output_active{}, output_hdr10{};
		float output_white = 1.0f, output_headroom = 1.0f;
		bool under_gamescope{}, gamescope_hdr{}; // gamescope_hdr: its screen is in HDR, as of the last look
		float gamescope_white = 203.0f; // nits; gamescope's own default until Steam's setting is read
		std::uint64_t gamescope_look{}; // SDL ticks of the next look
		VkRenderPass output_pass{};
		VkPipeline output_pipeline{};
		VkShaderModule output_shader{};
		std::vector<swap_image> images;
		std::uint32_t image_index{};
		bool intermediate{}, recreate = true, in_pass{}, acquire_pending{}, target_ready{};
		vsync_mode vsync = vsync_mode::on;

		VkDescriptorSetLayout texture_layout{}, uniform_layout{};
		std::vector<VkDescriptorPool> descriptor_pools;
		VkPipelineLayout pipeline_layout{};
		std::array<VkShaderModule, 7> modules{};
		std::map<std::uint32_t, texture> textures;
		std::map<std::uint32_t, buffer> static_vertices;
		std::map<std::uint32_t, layout> layouts;
		std::map<std::uint32_t, pipeline> pipelines;
		std::uint32_t next_handle = 1;
		std::uint32_t bound_texture{}, bound_vertex{}, bound_index{}, bound_pipeline{};
		draw_parameters params;
		level_view_uniforms level_view;
		level_draw_uniforms level_draw;

		~state();
		void init(const char* title, int width, int height);
		void create_instance();
		void create_device();
		void create_resources();
		bool rebuild(drawable_extent size);
		void release_swapchain();
		void release_pipelines();
		VkSampleCountFlagBits choose_samples(int requested, VkFormat colour_format) const;
		VkRenderPass make_render_pass(VkSampleCountFlagBits pass_samples, VkFormat colour_format);
		void configure_hdr(int requested);
		void release_hdr();
		VkFramebuffer make_framebuffer(VkRenderPass pass, std::span<const VkImageView> attachments);
		VkPipeline make_pipeline(const pipeline_desc& desc, VkSampleCountFlagBits pass_samples, VkRenderPass pass,
			VkShaderModule fullscreen_fragment = {});
		bool screen_hdr() const;
		void look_at_gamescope();
		bool want_output() const;
		void read_output_levels();
		void renew_surface();
		bool surface_stale{}; // make a new surface at the next rebuild
		std::uint64_t settle_at{}; // SDL ticks: rebuild once more after an HDR change, 0 = none due
		void retire(VkPipeline pipeline);
		VkShaderModule make_shader(std::span<const std::uint32_t> words);
		VkImage colour_image() const;
		void begin_pass();
		void end_pass();
		void clear_depth();
		void clear(VkRect2D rect, float red, float green, float blue);
		void begin_commands(VkCommandBuffer command);
		void submit(bool present);
		void wait(VkFence fence);
		void create_frame_commands(frame& frame);
		VkSemaphore semaphore();
		VkFence fence(VkFenceCreateFlags flags);
		void transition(VkCommandBuffer command, VkImage pixels, VkImageLayout old_layout, VkImageLayout new_layout,
			VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags previous, VkAccessFlags next,
			std::uint32_t levels = 1);
		std::uint32_t memory_type(std::uint32_t mask, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const;
		buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage);
		void release(buffer& data);
		void flush(const buffer& data);
		image make_image(VkFormat format, VkExtent2D size, std::uint32_t levels, VkImageUsageFlags usage,
			VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT, VkSampleCountFlagBits image_samples = VK_SAMPLE_COUNT_1_BIT);
		VkImageView view(VkImage handle, VkFormat format, std::uint32_t levels,
			VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);
		void release(image& pixels);
		void release(texture& tex);
		descriptor_set allocate_descriptor(VkDescriptorSetLayout layout);
		void release(descriptor_set& descriptor);
		void retire(texture& tex);
		void retire(buffer& data);
		void create_sampling(texture& tex, VkImageView view, bool nearest = false);
		void record_texture_uploads(VkCommandBuffer command);
		void release(upload_storage& uploads);
		std::chrono::nanoseconds read_gpu_time(frame& frame);
		slice arena_slice(VkDeviceSize size, VkDeviceSize alignment);
		slice stream(std::span<const std::byte> bytes);
		void bind_uniforms();
		int bind_draw();
		texture make_texture(rgba8_image base, texture_sampler sampler, std::span<const rgba8_image> mips);
	};


	vulkan_device::state::~state()
	{
		if(device)
		{
			if(vk.DeviceWaitIdle && !device_lost) vk.DeviceWaitIdle(device);
			release_swapchain();
			release_pipelines();
			for(auto& [id, tex] : textures) release(tex);
			for(auto& [id, data] : static_vertices) release(data);
			for(auto& frame : frames)
			{
				for(auto& tex : frame.retired) release(tex);
				for(auto& chunk : frame.arena) release(chunk);
				for(auto& data : frame.retired_buffers) release(data);
				for(const auto pipeline : frame.retired_pipelines) vk.DestroyPipeline(device, pipeline, nullptr);
				release(frame.uploads);
				if(frame.timestamps) vk.DestroyQueryPool(device, frame.timestamps, nullptr);
				if(frame.complete) vk.DestroyFence(device, frame.complete, nullptr);
				if(frame.acquired) vk.DestroySemaphore(device, frame.acquired, nullptr);
				if(frame.pool) vk.DestroyCommandPool(device, frame.pool, nullptr);
			}
			release(pending_uploads);
			for(const auto module : modules)
				if(module) vk.DestroyShaderModule(device, module, nullptr);
			for(const auto pool : descriptor_pools)
				if(pool) vk.DestroyDescriptorPool(device, pool, nullptr);
			if(fullscreen_shader) vk.DestroyShaderModule(device, fullscreen_shader, nullptr);
			if(tone_map_shader) vk.DestroyShaderModule(device, tone_map_shader, nullptr);
			if(output_shader) vk.DestroyShaderModule(device, output_shader, nullptr);
			if(pipeline_layout) vk.DestroyPipelineLayout(device, pipeline_layout, nullptr);
			if(texture_layout) vk.DestroyDescriptorSetLayout(device, texture_layout, nullptr);
			if(uniform_layout) vk.DestroyDescriptorSetLayout(device, uniform_layout, nullptr);
			if(vk.DestroyDevice) vk.DestroyDevice(device, nullptr);
		}
		if(surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
		if(messenger)
		{
			const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
				vk.get_proc(instance, "vkDestroyDebugUtilsMessengerEXT"));
			destroy(instance, messenger, nullptr);
		}
		if(instance && vk.DestroyInstance) vk.DestroyInstance(instance, nullptr);
		if(window) SDL_DestroyWindow(window);
		if(library_loaded) SDL_Vulkan_UnloadLibrary();
	}

	void vulkan_device::state::init(const char* title, int width, int height)
	{
		device_lost = false; // the flag is file-wide (check() sets it): a new device starts healthy
		if(!SDL_Vulkan_LoadLibrary(nullptr))
			throw render_device_error(SDL_GetError());
		library_loaded = true;
		vk.load_global();
		window = SDL_CreateWindow(title, width, height,
			SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
		if(!window)
			throw render_device_error(SDL_GetError());
		create_instance();
		if(!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface))
			throw render_device_error(SDL_GetError());
		create_device();
		create_resources();
	}

	void vulkan_device::state::create_instance()
	{
		std::uint32_t version = 0;
		check(vk.EnumerateInstanceVersion(&version), "query Vulkan version");
		if(version < VK_API_VERSION_1_1)
			throw render_device_error("Vulkan 1.1 is required");
		std::uint32_t count = 0;
		const char* const* required = SDL_Vulkan_GetInstanceExtensions(&count);
		if(!required)
			throw render_device_error(SDL_GetError());
		std::vector<const char*> extensions(required, required + count);
		std::vector<const char*> layers;
		const auto offered = enumerate<VkExtensionProperties>([&](auto n, auto out) {
			return vk.EnumerateInstanceExtensionProperties(nullptr, n, out);
		});
		colour_spaces = std::ranges::any_of(offered, [](const auto& extension) {
			return std::string_view(extension.extensionName) == VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
		});
		if(colour_spaces) extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
		bool debug_utils = false;
#ifndef NDEBUG
		const auto available_layers = enumerate<VkLayerProperties>(vk.EnumerateInstanceLayerProperties);
		if(std::ranges::any_of(available_layers, [](const auto& layer) {
			return std::string_view(layer.layerName) == "VK_LAYER_KHRONOS_validation";
		}))
		{
			layers.push_back("VK_LAYER_KHRONOS_validation");
			const auto available_extensions = enumerate<VkExtensionProperties>([&](auto n, auto out) {
				return vk.EnumerateInstanceExtensionProperties(nullptr, n, out);
			});
			debug_utils = std::ranges::any_of(available_extensions, [](const auto& extension) {
				return std::string_view(extension.extensionName) == VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
			});
			if(debug_utils) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		}
		SDL_Log("Vulkan validation: %s", layers.empty() ? "layer unavailable" :
			debug_utils ? "enabled" : "enabled (debug messenger unavailable)");
#endif
		auto debug = vk_info<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
		debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
		debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
			VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
		debug.pfnUserCallback = validation_message;
		auto application = vk_info<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
		application.pApplicationName = "OpenRayman";
		application.apiVersion = VK_API_VERSION_1_1;
		auto info = vk_info<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
		info.pNext = debug_utils ? &debug : nullptr;
		info.pApplicationInfo = &application;
		info.enabledExtensionCount = std::uint32_t(extensions.size());
		info.ppEnabledExtensionNames = extensions.data();
		info.enabledLayerCount = std::uint32_t(layers.size());
		info.ppEnabledLayerNames = layers.data();
		check(vk.CreateInstance(&info, nullptr, &instance), "create Vulkan instance");
		vk.load_instance(instance);
		if(debug_utils)
		{
			const auto create = entry<PFN_vkCreateDebugUtilsMessengerEXT>(
				vk.get_proc(instance, "vkCreateDebugUtilsMessengerEXT"), "vkCreateDebugUtilsMessengerEXT");
			check(create(instance, &debug, nullptr, &messenger), "create Vulkan debug messenger");
		}
	}

	void vulkan_device::state::create_device()
	{
		const auto adapters = enumerate<VkPhysicalDevice>([&](auto n, auto out) {
			return vk.EnumeratePhysicalDevices(instance, n, out);
		});
		int best = 0;
		VkPhysicalDeviceProperties selected{};
		for(const auto adapter : adapters)
		{
			VkPhysicalDeviceProperties properties{};
			vk.GetPhysicalDeviceProperties(adapter, &properties);
			if(properties.apiVersion < VK_API_VERSION_1_1) continue;
			const auto extensions = enumerate<VkExtensionProperties>([&](auto n, auto out) {
				return vk.EnumerateDeviceExtensionProperties(adapter, nullptr, n, out);
			});
			if(std::ranges::none_of(extensions, [](const auto& ext) {
				return std::string_view(ext.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
			})) continue;

			std::uint32_t count = 0;
			vk.GetPhysicalDeviceQueueFamilyProperties(adapter, &count, nullptr);
			std::vector<VkQueueFamilyProperties> families(count);
			vk.GetPhysicalDeviceQueueFamilyProperties(adapter, &count, families.data());
			std::uint32_t draw_family = count, show_family = count;
			for(std::uint32_t i = 0; i < count; ++i)
			{
				if(!families[i].queueCount) continue;
				VkBool32 supports_present = false;
				check(vk.GetPhysicalDeviceSurfaceSupportKHR(adapter, i, surface, &supports_present), "query Vulkan present queue");
				const bool supports_draw = families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT;
				if(supports_draw && supports_present)
				{
					draw_family = show_family = i;
					break;
				}
				if(supports_draw && draw_family == count) draw_family = i;
				if(supports_present && show_family == count) show_family = i;
			}
			if(draw_family == count || show_family == count) continue;
			VkSurfaceCapabilitiesKHR capabilities{};
			check(vk.GetPhysicalDeviceSurfaceCapabilitiesKHR(adapter, surface, &capabilities), "query Vulkan surface capabilities");
			const auto formats = enumerate<VkSurfaceFormatKHR>([&](auto n, auto out) {
				return vk.GetPhysicalDeviceSurfaceFormatsKHR(adapter, surface, n, out);
			});
			const auto target = vulkan::choose_colour_target(formats, capabilities.supportedUsageFlags);
			if(!target) continue;
			VkFormatProperties attachment{}, rgba{};
			vk.GetPhysicalDeviceFormatProperties(adapter, target->attachment, &attachment);
			vk.GetPhysicalDeviceFormatProperties(adapter, VK_FORMAT_R8G8B8A8_UNORM, &rgba);
			constexpr auto target_features = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
				VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
			constexpr auto texture_features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
				VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
			if((attachment.optimalTilingFeatures & target_features) != target_features ||
				(rgba.optimalTilingFeatures & texture_features) != texture_features) continue;
			VkFormat candidate_depth = VK_FORMAT_UNDEFINED;
			for(const auto format : {VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM})
			{
				VkFormatProperties depth{};
				vk.GetPhysicalDeviceFormatProperties(adapter, format, &depth);
				if(depth.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
				{
					candidate_depth = format;
					break;
				}
			}
			if(candidate_depth == VK_FORMAT_UNDEFINED) continue;
			const int score = 1 + (draw_family == show_family ? 2 : 0) +
				(properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 1 : 0);
			if(score > best)
			{
				best = score;
				physical = adapter;
				selected = properties;
				depth_format = candidate_depth;
				graphics_family = draw_family;
				timestamp_bits = families[draw_family].timestampValidBits;
				timestamp_period = properties.limits.timestampPeriod;
				present_family = show_family;
			}
		}
		if(!physical)
			throw render_device_error("no Vulkan 1.1 device with graphics, presentation and a capturable RGBA8 target");
		vk.GetPhysicalDeviceMemoryProperties(physical, &memory);
		uniform_alignment = std::max<VkDeviceSize>(16, selected.limits.minUniformBufferOffsetAlignment);
		VkPhysicalDeviceFeatures available{}, enabled{};
		vk.GetPhysicalDeviceFeatures(physical, &available);
		enabled.samplerAnisotropy = available.samplerAnisotropy;
		if(enabled.samplerAnisotropy) anisotropy = std::min(16.0f, selected.limits.maxSamplerAnisotropy);

		const float priority = 1.0f;
		std::array queues = {
			vk_info<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO),
			vk_info<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO)};
		queues[0].queueFamilyIndex = graphics_family;
		queues[1].queueFamilyIndex = present_family;
		for(auto& queue : queues)
		{
			queue.queueCount = 1;
			queue.pQueuePriorities = &priority;
		}
		const char* extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
		auto info = vk_info<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
		info.queueCreateInfoCount = graphics_family == present_family ? 1 : 2;
		info.pQueueCreateInfos = queues.data();
		info.enabledExtensionCount = 1;
		info.ppEnabledExtensionNames = &extension;
		info.pEnabledFeatures = &enabled;
		check(vk.CreateDevice(physical, &info, nullptr, &device), "create Vulkan device");
		vk.load_device(device);
		vk.GetDeviceQueue(device, graphics_family, 0, &graphics);
		vk.GetDeviceQueue(device, present_family, 0, &present_queue);
		SDL_Log("Vulkan 1.1: %s (driver API %u.%u.%u)", selected.deviceName, VK_API_VERSION_MAJOR(selected.apiVersion),
			VK_API_VERSION_MINOR(selected.apiVersion), VK_API_VERSION_PATCH(selected.apiVersion));
	}

	void vulkan_device::state::create_resources()
	{
		for(auto& frame : frames)
		{
			create_frame_commands(frame);
			frame.acquired = semaphore();
			frame.complete = fence(VK_FENCE_CREATE_SIGNALED_BIT);
			if(timestamp_bits)
			{
				auto query = vk_info<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
				query.queryType = VK_QUERY_TYPE_TIMESTAMP;
				query.queryCount = 2;
				check(vk.CreateQueryPool(device, &query, nullptr, &frame.timestamps), "create Vulkan timestamp queries");
			}
		}
		const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
			VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
		auto layout = vk_info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
		layout.bindingCount = 1;
		layout.pBindings = &binding;
		check(vk.CreateDescriptorSetLayout(device, &layout, nullptr, &texture_layout), "create Vulkan texture layout");
		const VkDescriptorSetLayoutBinding blocks[] = {
			{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, draw_stages, nullptr},
			{1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, draw_stages, nullptr}
		};
		layout.bindingCount = 2;
		layout.pBindings = blocks;
		check(vk.CreateDescriptorSetLayout(device, &layout, nullptr, &uniform_layout), "create Vulkan uniform layout");
		const VkDescriptorSetLayout set_layouts[] = {texture_layout, uniform_layout};
		const VkPushConstantRange constants{draw_stages, 0, sizeof(output_parameters)};
		auto pipeline_info = vk_info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
		pipeline_info.setLayoutCount = 2;
		pipeline_info.pSetLayouts = set_layouts;
		pipeline_info.pushConstantRangeCount = 1;
		pipeline_info.pPushConstantRanges = &constants;
		check(vk.CreatePipelineLayout(device, &pipeline_info, nullptr, &pipeline_layout), "create Vulkan pipeline layout");
		modules[0] = make_shader(quad_vert);
		modules[1] = make_shader(browser_frag);
		modules[2] = make_shader(profiler_frag);
		modules[3] = make_shader(image_vert);
		modules[4] = make_shader(image_frag);
		modules[5] = make_shader(level_vert);
		modules[6] = make_shader(level_frag);
	}

	VkShaderModule vulkan_device::state::make_shader(std::span<const std::uint32_t> words)
	{
		auto info = vk_info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
		info.codeSize = words.size_bytes();
		info.pCode = words.data();
		VkShaderModule module{};
		check(vk.CreateShaderModule(device, &info, nullptr, &module), "create Vulkan shader module");
		return module;
	}


	// After an HDR change the driver can go on showing a reused surface the old way (user,
	// 2026-12-22: the monitor's HDR switched off, the picture stayed HDR), so start from a new one.
	void vulkan_device::state::renew_surface()
	{
		check(vk.DeviceWaitIdle(device), "wait for Vulkan surface");
		release_swapchain();
		if(surface) SDL_Vulkan_DestroySurface(instance, std::exchange(surface, {}), nullptr);
		if(!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface))
			throw render_device_error(SDL_GetError());
		VkBool32 presents = VK_FALSE;
		check(vk.GetPhysicalDeviceSurfaceSupportKHR(physical, present_family, surface, &presents), "query Vulkan presentation");
		if(!presents) throw render_device_error("The Vulkan device can't present to the new surface");
		surface_stale = false;
	}

	bool vulkan_device::state::rebuild(drawable_extent size)
	{
		if(surface_stale) renew_surface();
		VkSurfaceCapabilitiesKHR caps{};
		check(vk.GetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps), "query Vulkan surface capabilities");
		VkExtent2D chosen = caps.currentExtent;
		if(chosen.width == std::numeric_limits<std::uint32_t>::max())
			chosen = {std::clamp(std::uint32_t(size.width), caps.minImageExtent.width, caps.maxImageExtent.width),
				std::clamp(std::uint32_t(size.height), caps.minImageExtent.height, caps.maxImageExtent.height)};
		if(!chosen.width || !chosen.height) return false;

		const auto formats = enumerate<VkSurfaceFormatKHR>([&](auto n, auto out) {
			return vk.GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, n, out);
		});
		auto target = vulkan::choose_colour_target(formats, caps.supportedUsageFlags);
		VkColorSpaceKHR colour_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
		output_active = false;
		if(want_output())
		{
			VkFormatProperties properties{};
			vk.GetPhysicalDeviceFormatProperties(physical, hdr_format, &properties);
			constexpr auto needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
				VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT;
			const auto hdr = colour_spaces ? vulkan::choose_hdr_target(formats, caps.supportedUsageFlags) : std::nullopt;
			if(hdr && (properties.optimalTilingFeatures & needed) == needed)
			{
				target = vulkan::colour_target{hdr->format, hdr_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
				colour_space = hdr->colorSpace;
				output_active = true;
				output_hdr10 = hdr->colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
				read_output_levels();
			}
			else
			{
				output_failed = true; // don't try again every frame; a change of screen or setting does
				SDL_Log("HDR output unavailable; using SDR: %s", hdr ? "no float target" : "the driver offers no HDR format here");
			}
		}
		if(!target) throw render_device_error("Vulkan surface has no capturable SDR format");
		const auto modes = enumerate<VkPresentModeKHR>([&](auto n, auto out) {
			return vk.GetPhysicalDeviceSurfacePresentModesKHR(physical, surface, n, out);
		});
		const auto mode = vulkan::choose_present_mode(vsync, modes);
		check(vk.DeviceWaitIdle(device), "wait for Vulkan swapchain");
		release_swapchain();
		extent = chosen;
		if(target_format != target->attachment)
		{
			release_pipelines();
			target_format = target->attachment;
		}
		intermediate = output_active || target->intermediate();
		window_size = size;

		auto info = vk_info<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
		info.surface = surface;
		info.minImageCount = caps.maxImageCount ? std::min(caps.minImageCount + 1, caps.maxImageCount) : caps.minImageCount + 1;
		info.imageFormat = target->surface;
		info.imageColorSpace = colour_space;
		info.imageExtent = extent;
		info.imageArrayLayers = 1;
		info.imageUsage = target->swap_usage;
		const std::uint32_t families[] = {graphics_family, present_family};
		if(graphics_family != present_family)
		{
			info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
			info.queueFamilyIndexCount = 2;
			info.pQueueFamilyIndices = families;
		}
		info.preTransform = caps.currentTransform;
		// Prefer an opaque window; a surface may offer only one of the other composite modes.
		for(const auto alpha : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
			VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
			if(caps.supportedCompositeAlpha & alpha)
			{
				info.compositeAlpha = alpha;
				break;
			}
		info.presentMode = mode;
		info.clipped = VK_TRUE;
		const auto result = vk.CreateSwapchainKHR(device, &info, nullptr, &swapchain);
		if(result == VK_ERROR_OUT_OF_DATE_KHR)
		{
			recreate = true;
			return false;
		}
		if(result != VK_SUCCESS && output_active && result != VK_ERROR_DEVICE_LOST)
		{
			SDL_Log("HDR output unavailable; using SDR: the swapchain can't be created (%d)", int(result));
			swapchain = {};
			output_failed = true;
			return rebuild(size);
		}
		check(result, "create Vulkan swapchain");
		if(!render_pass) render_pass = make_render_pass(VK_SAMPLE_COUNT_1_BIT, target_format);
		samples = choose_samples(requested_samples, target_format);
		if(samples > VK_SAMPLE_COUNT_1_BIT) msaa_pass = make_render_pass(samples, target_format);
		if(output_active)
		{
			if(!fullscreen_shader) fullscreen_shader = make_shader(fullscreen_vert);
			if(!output_shader) output_shader = make_shader(hdr_output_frag);
			output_pass = make_render_pass(VK_SAMPLE_COUNT_1_BIT, target->surface);
			output_pipeline = make_pipeline({shader_id::level, {}, primitive::triangles, {}},
				VK_SAMPLE_COUNT_1_BIT, output_pass, output_shader);
		}
		const auto handles = enumerate<VkImage>([&](auto n, auto out) {
			return vk.GetSwapchainImagesKHR(device, swapchain, n, out);
		});
		images.resize(handles.size());
		for(std::size_t i = 0; i < handles.size(); ++i)
		{
			auto& image = images[i];
			image.present_image = handles[i];
			image.rendered = semaphore();
			if(intermediate)
				image.intermediate = make_image(target_format, extent, 1,
					VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
						(output_active ? VK_IMAGE_USAGE_SAMPLED_BIT : 0));
			if(!intermediate || output_active)
				image.present_view = view(image.present_image, target->surface, 1);
			image.depth = make_image(depth_format, extent, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
				VK_IMAGE_ASPECT_DEPTH_BIT);
			const auto colour = intermediate ? image.intermediate.view : image.present_view;
			const VkImageView attachments[] = {colour, image.depth.view};
			image.framebuffer = make_framebuffer(render_pass, attachments);
			if(output_active)
			{
				create_sampling(image.composed, image.intermediate.view, true);
				const VkImageView output_attachments[] = {image.present_view, image.depth.view};
				image.output_framebuffer = make_framebuffer(output_pass, output_attachments);
			}
			if(msaa_pass)
			{
				image.msaa_colour = make_image(target_format, extent, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
					VK_IMAGE_ASPECT_COLOR_BIT, samples);
				image.msaa_depth = make_image(depth_format, extent, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
					VK_IMAGE_ASPECT_DEPTH_BIT, samples);
				const VkImageView scene_attachments[] = {image.msaa_colour.view, image.msaa_depth.view, colour};
				image.msaa_framebuffer = make_framebuffer(msaa_pass, scene_attachments);
			}
		}
		recreate = false;
		const char* name = mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE" :
			mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? "FIFO_RELAXED" : "FIFO";
		SDL_Log("Vulkan vsync %s: %s, %ux%u, %s colour target", vsync_name(vsync), name,
			extent.width, extent.height, output_active ? "HDR float" : intermediate ? "intermediate UNORM" : "swapchain UNORM");
		if(output_active)
			SDL_Log("HDR output: %s, white %.0f nits, peak %.0f nits", output_hdr10 ? "HDR10" : "scRGB",
				output_white * 80.0f, output_white * output_headroom * 80.0f);
		if(requested_samples > 1)
			SDL_Log("Vulkan scene MSAA: %ux (requested %dx)", unsigned(samples), requested_samples);
		return true;
	}

	// The highest count, at most the one asked for, that both the colour format and the depth take.
	VkSampleCountFlagBits vulkan_device::state::choose_samples(int requested, VkFormat colour_format) const
	{
		if(requested <= 1) return VK_SAMPLE_COUNT_1_BIT;
		VkImageFormatProperties colour{}, depth{};
		check(vk.GetPhysicalDeviceImageFormatProperties(physical, colour_format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
			VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &colour), "query Vulkan colour sample counts");
		check(vk.GetPhysicalDeviceImageFormatProperties(physical, depth_format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
			VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &depth), "query Vulkan depth sample counts");
		const auto supported = colour.sampleCounts & depth.sampleCounts;
		for(const auto count : {VK_SAMPLE_COUNT_8_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_2_BIT})
			if(unsigned(count) <= unsigned(requested) && (supported & count)) return count;
		return VK_SAMPLE_COUNT_1_BIT;
	}

	VkFramebuffer vulkan_device::state::make_framebuffer(VkRenderPass pass, std::span<const VkImageView> attachments)
	{
		auto info = vk_info<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
		info.renderPass = pass;
		info.attachmentCount = std::uint32_t(attachments.size());
		info.pAttachments = attachments.data();
		info.width = extent.width;
		info.height = extent.height;
		info.layers = 1;
		VkFramebuffer framebuffer{};
		check(vk.CreateFramebuffer(device, &info, nullptr, &framebuffer), "create Vulkan framebuffer");
		return framebuffer;
	}

	VkRenderPass vulkan_device::state::make_render_pass(VkSampleCountFlagBits pass_samples,
		VkFormat colour_format)
	{
		VkAttachmentDescription colour{};
		colour.format = colour_format;
		colour.samples = VK_SAMPLE_COUNT_1_BIT;
		colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		colour.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		colour.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		colour.initialLayout = colour.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		VkAttachmentDescription depth{};
		depth.format = depth_format;
		depth.samples = VK_SAMPLE_COUNT_1_BIT;
		depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
		const bool multisampled = pass_samples != VK_SAMPLE_COUNT_1_BIT;
		auto resolve = colour;
		resolve.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		if(multisampled)
		{
			colour.samples = depth.samples = pass_samples;
			colour.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			colour.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			colour.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		}
		const VkAttachmentDescription attachments[] = {colour, depth, resolve};
		const VkAttachmentReference attachment{0, colour.finalLayout};
		const VkAttachmentReference resolve_attachment{2, resolve.finalLayout};
		const VkAttachmentReference depth_attachment{1, depth.finalLayout};
		VkSubpassDescription subpass{};
		subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass.colorAttachmentCount = 1;
		subpass.pColorAttachments = &attachment;
		subpass.pDepthStencilAttachment = &depth_attachment;
		if(multisampled) subpass.pResolveAttachments = &resolve_attachment;
		auto info = vk_info<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
		info.attachmentCount = multisampled ? 3 : 2;
		info.pAttachments = attachments;
		info.subpassCount = 1;
		info.pSubpasses = &subpass;
		VkRenderPass pass{};
		check(vk.CreateRenderPass(device, &info, nullptr, &pass), "create Vulkan render pass");
		return pass;
	}

	void vulkan_device::state::configure_hdr(int requested)
	{
		if(hdr_pass)
		{
			check(vk.DeviceWaitIdle(device), "wait for Vulkan HDR targets");
			release_hdr();
		}
		hdr_sample_request = requested;

		try
		{
			VkFormatProperties properties{};
			vk.GetPhysicalDeviceFormatProperties(physical, hdr_format, &properties);
			constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
				VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
			if((properties.optimalTilingFeatures & required) != required)
				throw render_device_error("RGBA16F needs colour attachment, blending and sampling support");
			// Clamp like the SDR scene: a GPU with 8x for 8-bit colour may take less for RGBA16F.
			hdr_samples = choose_samples(requested, hdr_format);

			const auto require_image = [&](VkFormat format, VkImageUsageFlags usage, VkSampleCountFlagBits count,
				const char* name) {
				VkImageFormatProperties caps{};
				check(vk.GetPhysicalDeviceImageFormatProperties(physical, format, VK_IMAGE_TYPE_2D,
					VK_IMAGE_TILING_OPTIMAL, usage, 0, &caps), name);
				if(!(caps.sampleCounts & count) || extent.width > caps.maxExtent.width || extent.height > caps.maxExtent.height)
					throw render_device_error(std::format("{} does not support {}x at {}x{}", name, unsigned(count),
						extent.width, extent.height));
			};
			require_image(hdr_format, hdr_resolved_usage, VK_SAMPLE_COUNT_1_BIT, "sampled RGBA16F colour");
			if(hdr_samples > VK_SAMPLE_COUNT_1_BIT)
				require_image(hdr_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, hdr_samples, "multisampled RGBA16F colour");
			require_image(depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, hdr_samples, "HDR scene depth");

			hdr_pass = make_render_pass(hdr_samples, hdr_format);
			for(auto& image : images)
			{
				image.hdr_colour.pixels = make_image(hdr_format, extent, 1, hdr_resolved_usage);
				create_sampling(image.hdr_colour, image.hdr_colour.pixels.view, true);
				image.hdr_depth = make_image(depth_format, extent, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
					VK_IMAGE_ASPECT_DEPTH_BIT, hdr_samples);
				const auto colour = image.hdr_colour.pixels.view;
				if(hdr_samples > VK_SAMPLE_COUNT_1_BIT)
				{
					image.hdr_msaa_colour = make_image(hdr_format, extent, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
						VK_IMAGE_ASPECT_COLOR_BIT, hdr_samples);
					const VkImageView attachments[] = {image.hdr_msaa_colour.view, image.hdr_depth.view, colour};
					image.hdr_framebuffer = make_framebuffer(hdr_pass, attachments);
				}
				else
				{
					const VkImageView attachments[] = {colour, image.hdr_depth.view};
					image.hdr_framebuffer = make_framebuffer(hdr_pass, attachments);
				}
			}
			if(!fullscreen_shader) fullscreen_shader = make_shader(fullscreen_vert);
			if(!tone_map_shader) tone_map_shader = make_shader(tone_map_frag);
			tone_map_pipeline = make_pipeline({shader_id::level, {}, primitive::triangles, {}},
				VK_SAMPLE_COUNT_1_BIT, render_pass, tone_map_shader);
			// Qualify the scene pipelines before recording commands so setup failures can use SDR.
			for(auto& [id, pipeline] : pipelines)
				if(pipeline.desc.shader == shader_id::level)
					pipeline.hdr_handle = make_pipeline(pipeline.desc, hdr_samples, hdr_pass);
		}
		catch(const render_device_error& error)
		{
			release_hdr();
			if(device_lost) throw;
			SDL_Log("Vulkan HDR unavailable; using SDR: %s", error.what());
			return;
		}
		SDL_Log("Vulkan HDR: RGBA16F scene, %ux MSAA, %s", unsigned(hdr_samples), output_active ? "HDR output" : "SDR tone mapping");
	}

	void vulkan_device::state::release_hdr()
	{
		if(!hdr_pass) return;
		if(tone_map_pipeline) vk.DestroyPipeline(device, std::exchange(tone_map_pipeline, {}), nullptr);
		for(auto& [id, pipeline] : pipelines)
			if(pipeline.hdr_handle) vk.DestroyPipeline(device, std::exchange(pipeline.hdr_handle, {}), nullptr);
		for(auto& image : images)
		{
			if(image.hdr_framebuffer) vk.DestroyFramebuffer(device, std::exchange(image.hdr_framebuffer, {}), nullptr);
			release(image.hdr_colour);
			release(image.hdr_msaa_colour);
			release(image.hdr_depth);
		}
		vk.DestroyRenderPass(device, std::exchange(hdr_pass, {}), nullptr);
	}

	void vulkan_device::state::release_swapchain()
	{
		release_hdr();
		hdr_sample_request = -1;
		if(output_pipeline) vk.DestroyPipeline(device, std::exchange(output_pipeline, {}), nullptr);
		for(auto& image : images)
		{
			if(image.output_framebuffer) vk.DestroyFramebuffer(device, image.output_framebuffer, nullptr);
			release(image.composed);
			if(image.framebuffer) vk.DestroyFramebuffer(device, image.framebuffer, nullptr);
			if(image.msaa_framebuffer) vk.DestroyFramebuffer(device, image.msaa_framebuffer, nullptr);
			if(image.rendered) vk.DestroySemaphore(device, image.rendered, nullptr);
			if(image.present_view) vk.DestroyImageView(device, image.present_view, nullptr);
			release(image.intermediate);
			release(image.depth);
			release(image.msaa_colour);
			release(image.msaa_depth);
		}
		images.clear();
		if(msaa_pass) vk.DestroyRenderPass(device, std::exchange(msaa_pass, {}), nullptr);
		if(output_pass) vk.DestroyRenderPass(device, std::exchange(output_pass, {}), nullptr);
		if(swapchain) vk.DestroySwapchainKHR(device, std::exchange(swapchain, {}), nullptr);
	}

	void vulkan_device::state::release_pipelines()
	{
		for(auto& [id, pipeline] : pipelines)
			for(auto& handle : pipeline.handles)
				if(handle) vk.DestroyPipeline(device, std::exchange(handle, {}), nullptr);
		if(render_pass) vk.DestroyRenderPass(device, std::exchange(render_pass, {}), nullptr);
	}

	void vulkan_device::state::retire(VkPipeline pipeline)
	{
		if(!pipeline) return;
		if(current)
			current->retired_pipelines.push_back(pipeline);
		else
			vk.DestroyPipeline(device, pipeline, nullptr);
	}

	VkPipeline vulkan_device::state::make_pipeline(const pipeline_desc& desc, VkSampleCountFlagBits pass_samples,
		VkRenderPass pass, VkShaderModule fullscreen_fragment)
	{
		const bool fullscreen = fullscreen_fragment != VK_NULL_HANDLE; // covers the screen from a picture already drawn
		const bool level = !fullscreen && desc.shader == shader_id::level;
		const bool quad = desc.shader == shader_id::browser || desc.shader == shader_id::profiler;
		const VkBool32 variant = fullscreen ? output_active : desc.shader == shader_id::browser || desc.shader == shader_id::dialog;
		const VkSpecializationMapEntry entry{0, 0, sizeof(variant)};
		const VkSpecializationInfo specialize{1, &entry, sizeof(variant), &variant};
		std::array stages = {
			vk_info<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO),
			vk_info<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO)};
		stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		stages[0].module = fullscreen ? fullscreen_shader : modules[level ? 5 : quad ? 0 : 3];
		if(!level && !fullscreen) stages[0].pSpecializationInfo = &specialize;
		stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		stages[1].module = fullscreen ? fullscreen_fragment :
			modules[level ? 6 : desc.shader == shader_id::browser ? 1 : desc.shader == shader_id::profiler ? 2 : 4];
		if(fullscreen && fullscreen_fragment == tone_map_shader) stages[1].pSpecializationInfo = &specialize;
		for(auto& stage : stages) stage.pName = "main";

		VkVertexInputBindingDescription binding{};
		auto vertices = vk_info<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
		if(!fullscreen)
		{
			const auto& layout = layouts.at(desc.layout.m_name);
			binding = {0, layout.stride, VK_VERTEX_INPUT_RATE_VERTEX};
			vertices.vertexBindingDescriptionCount = layout.buffer ? 1 : 0;
			vertices.pVertexBindingDescriptions = &binding;
			vertices.vertexAttributeDescriptionCount = std::uint32_t(layout.attributes.size());
			vertices.pVertexAttributeDescriptions = layout.attributes.data();
		}
		auto assembly = vk_info<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
		assembly.topology = desc.topology == primitive::triangles ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST :
			VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
		auto viewport = vk_info<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
		viewport.viewportCount = viewport.scissorCount = 1;
		auto raster = vk_info<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
		raster.polygonMode = VK_POLYGON_MODE_FILL;
		raster.lineWidth = 1.0f;
		raster.cullMode = desc.raster.cull == pipeline_cull::none ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
		raster.frontFace = desc.raster.cull == pipeline_cull::keep_cw ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
		raster.depthBiasEnable = desc.raster.depth_slope_bias != 0.0f || desc.raster.depth_constant_bias != 0.0f;
		raster.depthBiasSlopeFactor = desc.raster.depth_slope_bias;
		raster.depthBiasConstantFactor = desc.raster.depth_constant_bias;
		auto depth = vk_info<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
		depth.depthTestEnable = desc.raster.depth != depth_compare::disabled;
		depth.depthWriteEnable = desc.raster.depth_write;
		depth.depthCompareOp = desc.raster.depth == depth_compare::equal ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_LESS;
		auto sampling = vk_info<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
		sampling.rasterizationSamples = pass_samples;
		sampling.alphaToCoverageEnable = pass_samples != VK_SAMPLE_COUNT_1_BIT && desc.raster.alpha_to_coverage;
		VkPipelineColorBlendAttachmentState attachment{};
		if(desc.raster.colour_write)
			attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
				VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		attachment.blendEnable = desc.raster.blend != pipeline_blend::opaque;
		attachment.srcColorBlendFactor = desc.raster.blend == pipeline_blend::lightning
			? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_ALPHA;
		attachment.srcAlphaBlendFactor = desc.raster.blend == pipeline_blend::lightning
			? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
		attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor =
			desc.raster.blend == pipeline_blend::alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
		auto blend = vk_info<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
		blend.attachmentCount = 1;
		blend.pAttachments = &attachment;
		const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
		auto dynamic = vk_info<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
		dynamic.dynamicStateCount = 2;
		dynamic.pDynamicStates = dynamic_states;
		auto info = vk_info<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
		info.stageCount = std::uint32_t(stages.size());
		info.pStages = stages.data();
		info.pVertexInputState = &vertices;
		info.pInputAssemblyState = &assembly;
		info.pViewportState = &viewport;
		info.pRasterizationState = &raster;
		info.pMultisampleState = &sampling;
		info.pDepthStencilState = &depth;
		info.pColorBlendState = &blend;
		info.pDynamicState = &dynamic;
		info.layout = pipeline_layout;
		info.renderPass = pass;
		VkPipeline result{};
		check(vk.CreateGraphicsPipelines(device, nullptr, 1, &info, nullptr, &result), "create Vulkan graphics pipeline");
		return result;
	}

	VkImage vulkan_device::state::colour_image() const
	{
		const auto& image = images[image_index];
		return intermediate ? image.intermediate.handle : image.present_image;
	}

	void vulkan_device::state::begin_pass()
	{
		if(in_pass) return;
		const auto command = current->command;
		const auto& image = images[image_index];
		if(hdr_active)
		{
			// Once a frame, like target_ready: a pass ended and begun again mid-scene keeps what it drew.
			if(!hdr_ready)
				transition(command, image.hdr_colour.pixels.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
					colour_stage, colour_stage, 0, colour_access);
			hdr_ready = true;
		}
		else if(!target_ready)
		{
			transition(command, colour_image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				colour_stage, colour_stage, 0, colour_access);
			target_ready = true;
		}
		auto info = vk_info<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
		info.renderPass = hdr_active ? hdr_pass : scene_active ? msaa_pass : render_pass;
		info.framebuffer = hdr_active ? image.hdr_framebuffer : scene_active ? image.msaa_framebuffer : image.framebuffer;
		info.renderArea.extent = extent;
		VkClearValue clears[2]{};
		clears[1].depthStencil.depth = 1.0f;
		info.clearValueCount = 2;
		info.pClearValues = clears;
		vk.CmdBeginRenderPass(command, &info, VK_SUBPASS_CONTENTS_INLINE);
		const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
		vk.CmdSetViewport(command, 0, 1, &viewport);
		vk.CmdSetScissor(command, 0, 1, &info.renderArea);
		in_pass = true;
	}

	void vulkan_device::state::end_pass()
	{
		if(in_pass)
		{
			vk.CmdEndRenderPass(current->command);
			in_pass = false;
		}
	}

	void vulkan_device::state::clear_depth()
	{
		begin_pass();
		VkClearAttachment depth{};
		depth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
		depth.clearValue.depthStencil.depth = 1.0f;
		const VkClearRect area{{{}, extent}, 0, 1};
		vk.CmdClearAttachments(current->command, 1, &depth, 1, &area);
	}

	void vulkan_device::state::clear(VkRect2D rect, float red, float green, float blue)
	{
		begin_pass();
		VkClearAttachment colour{};
		colour.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		colour.clearValue.color = {{red, green, blue, 1.0f}};
		const VkClearRect area{rect, 0, 1};
		vk.CmdClearAttachments(current->command, 1, &colour, 1, &area);
	}

	void vulkan_device::state::transition(VkCommandBuffer command, VkImage pixels, VkImageLayout old_layout,
		VkImageLayout new_layout, VkPipelineStageFlags from, VkPipelineStageFlags to,
		VkAccessFlags previous, VkAccessFlags next, std::uint32_t levels)
	{
		auto barrier = vk_info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
		barrier.srcAccessMask = previous;
		barrier.dstAccessMask = next;
		barrier.oldLayout = old_layout;
		barrier.newLayout = new_layout;
		barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = pixels;
		barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
		vk.CmdPipelineBarrier(command, from, to, 0, 0, nullptr, 0, nullptr, 1, &barrier);
	}


	void vulkan_device::state::begin_commands(VkCommandBuffer command)
	{
		auto info = vk_info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
		info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		check(vk.BeginCommandBuffer(command, &info), "begin Vulkan commands");
	}

	void vulkan_device::state::submit(bool present)
	{
		auto& frame = *current;
		const bool upload = !texture_uploads.empty();
		const bool prepare = upload || frame.timestamps_written;
		if(prepare)
		{
			begin_commands(frame.prepare);
			if(frame.timestamps_written)
				vk.CmdResetQueryPool(frame.prepare, frame.timestamps, 0, 2);
			if(upload)
				record_texture_uploads(frame.prepare);
			check(vk.EndCommandBuffer(frame.prepare), "end Vulkan frame preparation commands");
		}
		check(vk.EndCommandBuffer(frame.command), "end Vulkan frame commands");
		if(frame.offset)
			for(std::size_t i = 0; i <= frame.chunk; ++i) flush(frame.arena[i]);
		check(vk.ResetFences(device, 1, &frame.complete), "reset Vulkan frame fence");
		const VkPipelineStageFlags attachment_stages = colour_stage | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
		const VkPipelineStageFlags wait_stage = intermediate ? attachment_stages | VK_PIPELINE_STAGE_TRANSFER_BIT : attachment_stages;
		auto info = vk_info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
		info.waitSemaphoreCount = acquire_pending ? 1 : 0;
		info.pWaitSemaphores = &frame.acquired;
		info.pWaitDstStageMask = &wait_stage;
		const VkCommandBuffer commands[] = {frame.prepare, frame.command};
		info.commandBufferCount = prepare ? 2 : 1;
		info.pCommandBuffers = prepare ? commands : &frame.command;
		info.signalSemaphoreCount = present ? 1 : 0;
		info.pSignalSemaphores = &images[image_index].rendered;
		check(vk.QueueSubmit(graphics, 1, &info, frame.complete), "submit Vulkan frame");
		acquire_pending = false;
		if(std::exchange(frame.timestamps_written, false))
			frame.timestamps_pending = true;
		if(upload)
		{
			// The draw and its texture copies share one submission and one completion fence.
			assert(frame.uploads.staging.empty() && frame.uploads.retired.empty());
			std::swap(pending_uploads, frame.uploads);
			texture_uploads.clear();
			upload_offset = 0;
			++upload_batch;
		}
	}

	void vulkan_device::state::wait(VkFence fence)
	{
		if(device_lost) throw render_device_error("wait for Vulkan fence (device lost)");
		check(vk.WaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "wait for Vulkan fence");
	}

	void vulkan_device::state::create_frame_commands(frame& frame)
	{
		auto info = vk_info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
		info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
		info.queueFamilyIndex = graphics_family;
		check(vk.CreateCommandPool(device, &info, nullptr, &frame.pool), "create Vulkan command pool");
		auto allocate = vk_info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
		allocate.commandPool = frame.pool;
		allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		allocate.commandBufferCount = 2;
		VkCommandBuffer commands[2]{};
		check(vk.AllocateCommandBuffers(device, &allocate, commands), "allocate Vulkan frame commands");
		frame.prepare = commands[0];
		frame.command = commands[1];
	}

	VkSemaphore vulkan_device::state::semaphore()
	{
		VkSemaphore result{};
		const auto info = vk_info<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
		check(vk.CreateSemaphore(device, &info, nullptr, &result), "create Vulkan semaphore");
		return result;
	}

	VkFence vulkan_device::state::fence(VkFenceCreateFlags flags)
	{
		VkFence result{};
		auto info = vk_info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
		info.flags = flags;
		check(vk.CreateFence(device, &info, nullptr, &result), "create Vulkan fence");
		return result;
	}

	std::uint32_t vulkan_device::state::memory_type(std::uint32_t mask, VkMemoryPropertyFlags required,
		VkMemoryPropertyFlags preferred) const
	{
		auto fallback = memory.memoryTypeCount;
		for(std::uint32_t i = 0; i < memory.memoryTypeCount; ++i)
		{
			const auto flags = memory.memoryTypes[i].propertyFlags;
			if(!(mask & (1u << i)) || (flags & required) != required) continue;
			if((flags & preferred) == preferred) return i;
			fallback = i;
		}
		if(fallback == memory.memoryTypeCount)
			throw render_device_error("no compatible Vulkan memory type");
		return fallback;
	}

	vulkan_device::state::buffer vulkan_device::state::make_buffer(VkDeviceSize size, VkBufferUsageFlags usage)
	{
		buffer result{};
		result.size = size;
		try
		{
			auto info = vk_info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
			info.size = size;
			info.usage = usage;
			check(vk.CreateBuffer(device, &info, nullptr, &result.handle), "create Vulkan buffer");
			VkMemoryRequirements requirements{};
			vk.GetBufferMemoryRequirements(device, result.handle, &requirements);
			auto allocation = vk_info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
			allocation.allocationSize = requirements.size;
			allocation.memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
				VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
			result.coherent = (memory.memoryTypes[allocation.memoryTypeIndex].propertyFlags &
				VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
			check(vk.AllocateMemory(device, &allocation, nullptr, &result.memory), "allocate Vulkan buffer memory");
			check(vk.BindBufferMemory(device, result.handle, result.memory, 0), "bind Vulkan buffer memory");
			check(vk.MapMemory(device, result.memory, 0, VK_WHOLE_SIZE, 0, &result.mapped), "map Vulkan buffer memory");
		}
		catch(...)
		{
			release(result);
			throw;
		}
		return result;
	}

	void vulkan_device::state::release(buffer& data)
	{
		release(data.uniforms);
		if(data.mapped) vk.UnmapMemory(device, data.memory);
		if(data.handle) vk.DestroyBuffer(device, data.handle, nullptr);
		if(data.memory) vk.FreeMemory(device, data.memory, nullptr);
		data = {};
	}

	void vulkan_device::state::flush(const buffer& data)
	{
		if(data.coherent) return;
		auto range = vk_info<VkMappedMemoryRange>(VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE);
		range.memory = data.memory;
		range.size = VK_WHOLE_SIZE;
		check(vk.FlushMappedMemoryRanges(device, 1, &range), "flush Vulkan uploads");
	}

	vulkan_device::state::image vulkan_device::state::make_image(VkFormat format, VkExtent2D size,
		std::uint32_t levels, VkImageUsageFlags usage, VkImageAspectFlags aspect, VkSampleCountFlagBits image_samples)
	{
		image result{};
		try
		{
			auto info = vk_info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
			info.imageType = VK_IMAGE_TYPE_2D;
			info.format = format;
			info.extent = {size.width, size.height, 1};
			info.mipLevels = levels;
			info.arrayLayers = 1;
			info.samples = image_samples;
			info.tiling = VK_IMAGE_TILING_OPTIMAL;
			info.usage = usage;
			check(vk.CreateImage(device, &info, nullptr, &result.handle), "create Vulkan image");
			VkMemoryRequirements requirements{};
			vk.GetImageMemoryRequirements(device, result.handle, &requirements);
			auto allocation = vk_info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
			allocation.allocationSize = requirements.size;
			allocation.memoryTypeIndex = memory_type(requirements.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
			check(vk.AllocateMemory(device, &allocation, nullptr, &result.memory), "allocate Vulkan image memory");
			check(vk.BindImageMemory(device, result.handle, result.memory, 0), "bind Vulkan image memory");
			result.view = view(result.handle, format, levels, aspect);
		}
		catch(...)
		{
			release(result);
			throw;
		}
		return result;
	}

	VkImageView vulkan_device::state::view(VkImage handle, VkFormat format, std::uint32_t levels, VkImageAspectFlags aspect)
	{
		VkImageView result{};
		auto info = vk_info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
		info.image = handle;
		info.viewType = VK_IMAGE_VIEW_TYPE_2D;
		info.format = format;
		info.subresourceRange = {aspect, 0, levels, 0, 1};
		check(vk.CreateImageView(device, &info, nullptr, &result), "create Vulkan image view");
		return result;
	}

	void vulkan_device::state::release(image& pixels)
	{
		if(pixels.view) vk.DestroyImageView(device, pixels.view, nullptr);
		if(pixels.handle) vk.DestroyImage(device, pixels.handle, nullptr);
		if(pixels.memory) vk.FreeMemory(device, pixels.memory, nullptr);
		pixels = {};
	}

	void vulkan_device::state::release(texture& tex)
	{
		release(tex.descriptor);
		if(tex.sampler) vk.DestroySampler(device, tex.sampler, nullptr);
		release(tex.pixels);
		tex = {};
	}

	vulkan_device::state::descriptor_set vulkan_device::state::allocate_descriptor(VkDescriptorSetLayout layout)
	{
		auto allocate = vk_info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
		allocate.descriptorSetCount = 1;
		allocate.pSetLayouts = &layout;
		descriptor_set result;
		for(const auto pool : descriptor_pools)
		{
			allocate.descriptorPool = pool;
			const auto status = vk.AllocateDescriptorSets(device, &allocate, &result.handle);
			if(status == VK_ERROR_OUT_OF_POOL_MEMORY || status == VK_ERROR_FRAGMENTED_POOL) continue;
			check(status, "allocate Vulkan descriptor set");
			result.pool = pool;
			return result;
		}
		const VkDescriptorPoolSize sizes[] = {
			{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512},
			{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 64}
		};
		auto info = vk_info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
		info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
		info.maxSets = 544;
		info.poolSizeCount = 2;
		info.pPoolSizes = sizes;
		auto& pool = descriptor_pools.emplace_back();
		check(vk.CreateDescriptorPool(device, &info, nullptr, &pool), "create Vulkan descriptor pool");
		allocate.descriptorPool = result.pool = pool;
		check(vk.AllocateDescriptorSets(device, &allocate, &result.handle), "allocate Vulkan descriptor set");
		return result;
	}

	void vulkan_device::state::release(descriptor_set& descriptor)
	{
		if(descriptor.handle) vk.FreeDescriptorSets(device, descriptor.pool, 1, &descriptor.handle);
		descriptor = {};
	}

	void vulkan_device::state::retire(texture& tex)
	{
		// Earlier submissions on this queue also complete before the current frame's fence.
		if(current)
		{
			auto& retired = current->retired.emplace_back();
			retired = std::exchange(tex, {});
		}
		else if(tex.pixels.handle && tex.upload_batch == upload_batch)
		{
			auto& retired = pending_uploads.retired.emplace_back();
			retired = std::exchange(tex, {});
		}
		else
		{
			if(!device_lost) vk.DeviceWaitIdle(device);
			release(tex);
		}
	}

	void vulkan_device::state::retire(buffer& data)
	{
		if(current)
			current->retired_buffers.push_back(std::exchange(data, {}));
		else
		{
			if(!device_lost) vk.DeviceWaitIdle(device);
			release(data);
		}
	}

	vulkan_device::state::slice vulkan_device::state::arena_slice(VkDeviceSize size, VkDeviceSize alignment)
	{
		auto& frame = *current;
		for(; frame.chunk < frame.arena.size(); ++frame.chunk, frame.offset = 0)
		{
			frame.offset = (frame.offset + alignment - 1) & ~(alignment - 1);
			if(frame.offset + size <= frame.arena[frame.chunk].size) break;
		}
		if(frame.chunk == frame.arena.size())
		{
			// Grow in separate chunks so already recorded bindings remain valid.
			auto& chunk = frame.arena.emplace_back();
			chunk = make_buffer(std::max<VkDeviceSize>(1024 * 1024, size),
				VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
		}
		const slice result{frame.arena[frame.chunk].handle, frame.offset};
		frame.offset += size;
		return result;
	}

	vulkan_device::state::slice vulkan_device::state::stream(std::span<const std::byte> bytes)
	{
		const auto result = arena_slice(bytes.size(), 4);
		const auto& chunk = current->arena[current->chunk];
		std::memcpy(static_cast<std::byte*>(chunk.mapped) + result.offset, bytes.data(), bytes.size());
		return result;
	}

	void vulkan_device::state::bind_uniforms()
	{
		// Keep both dynamic slices in the same chunk so they share a descriptor set.
		auto& frame = *current;
		const auto next_offset = (frame.offset + uniform_alignment - 1) & ~(uniform_alignment - 1);
		const bool reuse_view = frame.view_slice.handle && frame.view_snapshot == level_view &&
			frame.view_slice.handle == frame.arena[frame.chunk].handle &&
			next_offset + sizeof(level_draw) <= frame.arena[frame.chunk].size;
		const auto draw_offset = reuse_view ? 0 : (sizeof(level_view) + uniform_alignment - 1) & ~(uniform_alignment - 1);
		const auto data = arena_slice(draw_offset + sizeof(level_draw), uniform_alignment);
		auto& chunk = frame.arena[frame.chunk];
		if(!chunk.uniforms.handle)
		{
			chunk.uniforms = allocate_descriptor(uniform_layout);
			const VkDescriptorBufferInfo blocks[] = {
				{chunk.handle, 0, sizeof(level_view)}, {chunk.handle, 0, sizeof(level_draw)}
			};
			VkWriteDescriptorSet writes[2]{};
			for(std::uint32_t i = 0; i < 2; ++i)
			{
				writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				writes[i].dstSet = chunk.uniforms.handle;
				writes[i].dstBinding = i;
				writes[i].descriptorCount = 1;
				writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
				writes[i].pBufferInfo = &blocks[i];
			}
			vk.UpdateDescriptorSets(device, 2, writes, 0, nullptr);
		}
		auto* mapped = static_cast<std::byte*>(chunk.mapped) + data.offset;
		if(!reuse_view)
		{
			std::memcpy(mapped, &level_view, sizeof(level_view));
			frame.view_slice = data;
			frame.view_snapshot = level_view;
		}
		std::memcpy(mapped + draw_offset, &level_draw, sizeof(level_draw));
		const std::uint32_t offsets[] = {std::uint32_t(frame.view_slice.offset), std::uint32_t(data.offset + draw_offset)};
		vk.CmdBindDescriptorSets(current->command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout,
			1, 1, &chunk.uniforms.handle, 2, offsets);
	}

	vulkan_device::state::texture vulkan_device::state::make_texture(rgba8_image base, texture_sampler sampler,
		std::span<const rgba8_image> mips)
	{
		std::vector levels{base};
		levels.insert(levels.end(), mips.begin(), mips.end());
		std::vector<std::vector<std::uint8_t>> generated;
		if(!base.width || !base.height || base.pixels.size() != std::uint64_t(base.width) * base.height * 4)
			throw render_device_error("invalid Vulkan RGBA8 texture");
		if(mips.empty() && sampler.min == texture_min_filter::trilinear)
		{
			while(levels.back().width > 1 || levels.back().height > 1)
			{
				const auto source = levels.back();
				const auto width = std::max(1u, source.width / 2), height = std::max(1u, source.height / 2);
				auto& pixels = generated.emplace_back(std::size_t(width) * height * 4);
				for(std::uint32_t y = 0; y < height; ++y)
					for(std::uint32_t x = 0; x < width; ++x)
					{
						const auto x0 = x * source.width / width, x1 = (x + 1) * source.width / width;
						const auto y0 = y * source.height / height, y1 = (y + 1) * source.height / height;
						const auto count = (x1 - x0) * (y1 - y0);
						std::array<unsigned, 4> sum{};
						for(auto sy = y0; sy < y1; ++sy)
							for(auto sx = x0; sx < x1; ++sx)
								for(unsigned channel = 0; channel < 4; ++channel)
									sum[channel] += source.pixels[(std::size_t(sy) * source.width + sx) * 4 + channel];
						for(unsigned channel = 0; channel < 4; ++channel)
							pixels[(std::size_t(y) * width + x) * 4 + channel] = std::uint8_t((sum[channel] + count / 2) / count);
					}
				levels.push_back({width, height, pixels});
			}
		}

		VkDeviceSize total = 0;
		std::vector<VkBufferImageCopy> copies;
		for(std::uint32_t i = 0; i < levels.size(); ++i)
		{
			const auto& level = levels[i];
			const auto width = i ? std::max(1u, levels[i - 1].width / 2) : base.width;
			const auto height = i ? std::max(1u, levels[i - 1].height / 2) : base.height;
			if(level.width != width || level.height != height || level.pixels.size() != std::uint64_t(width) * height * 4 ||
				(i && levels[i - 1].width == 1 && levels[i - 1].height == 1))
				throw render_device_error("invalid Vulkan texture mip chain");
			VkBufferImageCopy copy{};
			copy.bufferOffset = total;
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
			copy.imageExtent = {width, height, 1};
			copies.push_back(copy);
			total += level.pixels.size();
		}

		texture result{};
		try
		{
			const auto count = std::uint32_t(levels.size());
			result.pixels = make_image(VK_FORMAT_R8G8B8A8_UNORM, {base.width, base.height}, count,
				VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
			result.sampling = sampler;
			result.levels = count;
			create_sampling(result, result.pixels.view);

			// RGBA8 mip sizes keep every copy offset aligned to the four-byte texel size.
			auto& chunks = pending_uploads.staging;
			if(chunks.empty() || upload_offset + total > chunks.back().size)
			{
				constexpr VkDeviceSize chunk_size = 8 * 1024 * 1024;
				auto& chunk = chunks.emplace_back();
				try
				{
					chunk = make_buffer(std::max(chunk_size, total), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
				}
				catch(...)
				{
					chunks.pop_back();
					throw;
				}
				upload_offset = 0;
			}
			const auto& staging = chunks.back();
			for(std::size_t i = 0; i < levels.size(); ++i)
			{
				copies[i].bufferOffset += upload_offset;
				std::memcpy(static_cast<std::byte*>(staging.mapped) + copies[i].bufferOffset,
					levels[i].pixels.data(), levels[i].pixels.size());
			}
			texture_uploads.push_back({result.pixels.handle, staging.handle, std::move(copies)});
			upload_offset += total;
			result.upload_batch = upload_batch;
		}
		catch(...)
		{
			release(result);
			throw;
		}
		return result;
	}

	void vulkan_device::state::record_texture_uploads(VkCommandBuffer command)
	{
		for(const auto& staging : pending_uploads.staging) flush(staging);
		std::vector<VkImageMemoryBarrier> barriers;
		barriers.reserve(texture_uploads.size());
		for(const auto& upload : texture_uploads)
		{
			auto barrier = vk_info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
			barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = upload.image;
			barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, std::uint32_t(upload.copies.size()), 0, 1};
			barriers.push_back(barrier);
		}
		vk.CmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			0, 0, nullptr, 0, nullptr, std::uint32_t(barriers.size()), barriers.data());
		for(const auto& upload : texture_uploads)
			vk.CmdCopyBufferToImage(command, upload.staging, upload.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				std::uint32_t(upload.copies.size()), upload.copies.data());
		for(auto& barrier : barriers)
		{
			barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		}
		vk.CmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			0, 0, nullptr, 0, nullptr, std::uint32_t(barriers.size()), barriers.data());
	}

	void vulkan_device::state::release(upload_storage& uploads)
	{
		for(auto& staging : uploads.staging) release(staging);
		uploads.staging.clear();
		for(auto& tex : uploads.retired) release(tex);
		uploads.retired.clear();
	}

	std::chrono::nanoseconds vulkan_device::state::read_gpu_time(frame& frame)
	{
		if(!std::exchange(frame.timestamps_pending, false)) return {};
		std::uint64_t ticks[2]{};
		const auto status = vk.GetQueryPoolResults(device, frame.timestamps, 0, 2, sizeof(ticks), ticks,
			sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT);
		if(status == VK_NOT_READY) return {};
		check(status, "read Vulkan timestamps");
		// Subtract modulo the counter width, including when the counter wraps.
		const auto mask = UINT64_MAX >> (64 - timestamp_bits);
		const auto elapsed = (ticks[1] - ticks[0]) & mask;
		return std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::duration<double, std::nano>(double(elapsed) * timestamp_period));
	}

	void vulkan_device::state::create_sampling(texture& tex, VkImageView view, bool nearest)
	{
		const auto sampler = tex.sampling;
		auto sampling = vk_info<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
		sampling.magFilter = sampler.mag == texture_mag_filter::nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		sampling.minFilter = nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		sampling.mipmapMode = sampler.min == texture_min_filter::trilinear ? VK_SAMPLER_MIPMAP_MODE_LINEAR :
			VK_SAMPLER_MIPMAP_MODE_NEAREST;
		sampling.maxLod = sampler.min == texture_min_filter::trilinear ? float(tex.levels - 1) : 0.25f;
		sampling.addressModeU = addressing(sampler.u);
		sampling.addressModeV = addressing(sampler.v);
		sampling.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		sampling.anisotropyEnable = sampler.anisotropic && anisotropy > 1.0f;
		sampling.maxAnisotropy = anisotropy;
		check(vk.CreateSampler(device, &sampling, nullptr, &tex.sampler), "create Vulkan sampler");
		tex.descriptor = allocate_descriptor(texture_layout);
		const VkDescriptorImageInfo image{tex.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		auto write = vk_info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
		write.dstSet = tex.descriptor.handle;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &image;
		vk.UpdateDescriptorSets(device, 1, &write, 0, nullptr);
	}

	vulkan_device::vulkan_device() : m(std::make_unique<state>()) {}
	vulkan_device::~vulkan_device() = default;

	void vulkan_device::open(const char* title, int width, int height, vsync_mode mode)
	{
		m->vsync = mode;
		const char* hdr = SDL_getenv("OPENRAYMAN_HDR");
		m->hdr_env = hdr != nullptr; // set: it decides, whatever Visual improvements says
		m->hdr_requested = hdr && std::string_view(hdr) == "1";
		const char* colours = SDL_getenv("OPENRAYMAN_HDR_COLOURS");
		const std::string_view chosen = colours ? colours : "";
		m->colours = chosen == "exact" ? state::output_colours::exact : chosen == "p3" ? state::output_colours::p3 : state::output_colours::screen;
		const char* output = SDL_getenv("OPENRAYMAN_HDR_OUTPUT");
		m->output_env = output != nullptr;
		m->output_forced = output && std::string_view(output) == "force"; // diagnostic: even with Windows' HDR off
		m->output_wanted = m->output_forced || (output && std::string_view(output) == "1");
		m->init(title, width, height);
		m->under_gamescope = gamescope::running();
		m->look_at_gamescope();
		const auto size = drawable_size();
		if(size.width > 0 && size.height > 0)
			m->rebuild(size);
	}

	SDL_Window* vulkan_device::window() const { return m->window; }

	void vulkan_device::set_scene_hdr(bool on) const
	{
		if(m->hdr_env || m->hdr_requested == on) return;
		m->hdr_requested = on;
		if(!on && m->hdr_pass)
		{
			check(m->vk.DeviceWaitIdle(m->device), "wait for Vulkan HDR targets");
			m->release_hdr();
		}
		m->hdr_sample_request = -1; // on: begin_frame builds the float targets for the next level frame
	}

	// Whether the system has HDR on for the screen the window is on.
	bool vulkan_device::state::screen_hdr() const
	{
		return output_forced || gamescope_hdr ||
			SDL_GetBooleanProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
	}

	// SDL has no HDR state for X11 windows. gamescope's Vulkan layer offers the HDR formats exactly
	// while its screen is in HDR, so the formats answer the question. Once a second is enough.
	void vulkan_device::state::look_at_gamescope()
	{
		if(!under_gamescope || !colour_spaces || !surface || SDL_GetTicks() < gamescope_look) return;
		gamescope_look = SDL_GetTicks() + 1000;
		const auto formats = enumerate<VkSurfaceFormatKHR>([&](auto n, auto out) {
			return vk.GetPhysicalDeviceSurfaceFormatsKHR(physical, surface, n, out);
		});
		gamescope_hdr = vulkan::choose_hdr_target(formats, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT).has_value();
		if(gamescope_hdr)
			gamescope_white = gamescope::sdr_white_nits().value_or(gamescope_white);
	}

	bool vulkan_device::state::want_output() const { return output_wanted && !output_failed && screen_hdr(); }

	// The screen's own red, green and blue, for the colours it shows with HDR off (hdr_output.frag).
	// Asked again when the window is on another screen. Without an answer (Linux) it's DCI-P3, about
	// what most HDR screens have.
	void vulkan_device::state::read_output_colours()
	{
		void* const screen = screen_of(window);
		if(output_matrix_ready && screen == output_screen && (!output_retry_at || SDL_GetTicks() < output_retry_at)) return;
		output_screen = screen;
		output_matrix_ready = true;
		const auto own = colours == output_colours::screen ? read_primaries(screen) : std::nullopt;
		// Windows may have no answer while the screens are changing.
		const bool retried = output_retry_at != 0;
		output_retry_at = screen && !own && colours == output_colours::screen ? SDL_GetTicks() + 10'000 : 0;
		if(retried && !own) return;
		const auto primaries = colours == output_colours::exact ? bt709_primaries : own.value_or(p3_primaries);
		const auto matrix = to_bt709(primaries);
		const auto brightness = rgb_to_xyz(primaries)[1];
		for(int column = 0; column < 3; column++)
		{
			for(int row = 0; row < 3; row++)
				output_matrix[column][row] = float(matrix[row][column]);
			output_matrix[column][3] = float(brightness[column]);
		}
		SDL_Log("HDR colours: %s, red %.3f,%.3f green %.3f,%.3f blue %.3f,%.3f", colours == output_colours::exact ? "exact" :
			own ? "the screen's own" : "DCI-P3", primaries.red[0], primaries.red[1], primaries.green[0], primaries.green[1],
			primaries.blue[0], primaries.blue[1]);
	}

	// White and peak as Windows gives them (the SDR brightness slider, the HDR calibration profile).
	void vulkan_device::state::read_output_levels()
	{
		read_output_colours();
		if(gamescope_hdr)
		{
			// gamescope doesn't tell the screen's peak, and TVs often leave it out of their EDID.
			constexpr float peak_nits = 1000.0f;
			output_white = gamescope_white / 80.0f;
			output_headroom = std::max(peak_nits / gamescope_white, 1.0f);
			return;
		}
		const auto properties = SDL_GetWindowProperties(window);
		output_white = std::max(SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f), 0.1f);
		output_headroom = std::max(SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f), 1.0f);
		if(output_forced && output_headroom <= 1.0f) // Windows' HDR is off: stand-ins, to test the path
		{
			output_white = 2.5f;
			output_headroom = 4.0f;
		}
	}

	void vulkan_device::set_hdr_output(bool on) const
	{
		if(m->output_env || m->output_wanted == on) return;
		m->output_wanted = on;
		m->output_failed = false; // begin_frame rebuilds the swapchain when this changes what it needs
	}

	void vulkan_device::set_hdr_colours(float strength) const { m->output_strength = strength; }

	bool vulkan_device::hdr_output_available() const
	{
		return m->colour_spaces && !m->output_env && m->screen_hdr();
	}

	void vulkan_device::set_vsync(vsync_mode mode) const
	{
		if(m->vsync != mode)
		{
			m->vsync = mode;
			m->recreate = true;
		}
	}

	drawable_extent vulkan_device::drawable_size() const
	{
		drawable_extent size;
		SDL_GetWindowSizeInPixels(m->window, &size.width, &size.height);
		return size;
	}

	drawable_extent vulkan_device::begin_frame(std::optional<int> level_samples)
	{
		const int scene_samples = level_samples.value_or(0);
		const auto size = drawable_size();
		if((SDL_GetWindowFlags(m->window) & SDL_WINDOW_MINIMIZED) || size.width <= 0 || size.height <= 0)
			return {};
		if(scene_samples != m->requested_samples)
		{
			m->requested_samples = scene_samples;
			// A zero-sample frame may be loading UI or the browser. Keep the scene
			// attachments until a different nonzero sample count is requested.
			if(scene_samples > 1 && m->swapchain && m->choose_samples(scene_samples, m->target_format) != m->samples)
				m->recreate = true;
		}
		// The system's HDR switch, the brightness slider or a move to another screen can change at any time.
		m->look_at_gamescope();
		const bool waiting = m->output_wanted && !m->screen_hdr();
		if(waiting && !m->output_waiting)
			SDL_Log("HDR output is waiting: the system has HDR off for this screen");
		m->output_waiting = waiting;
		if(!m->screen_hdr()) m->output_failed = false;
		if(m->swapchain && m->want_output() != m->output_active)
		{
			m->recreate = m->surface_stale = true; m->output_matrix_ready = false; m->output_retry_at = 0;
			m->settle_at = SDL_GetTicks() + 1000;
		}
		else if(m->settle_at && SDL_GetTicks() >= m->settle_at)
		{
			// The screen can still be switching over when the change is first seen.
			m->recreate = m->surface_stale = true; m->output_matrix_ready = false; m->output_retry_at = 0;
			m->settle_at = 0;
		}
		if(m->output_active) m->read_output_levels();
		if(m->recreate || size.width != m->window_size.width || size.height != m->window_size.height)
			if(!m->rebuild(size)) return {};
		if(m->hdr_requested && level_samples && scene_samples != m->hdr_sample_request)
			m->configure_hdr(scene_samples);
		auto& frame = m->frames[m->next_frame];
		m->wait(frame.complete);
		m->release(frame.uploads);
		for(auto& tex : frame.retired) m->release(tex);
		frame.retired.clear();
		frame.vertices.clear();
		frame.indices.clear();
		frame.overridden_buffer = 0;
		frame.view_slice = {};
		for(auto& data : frame.retired_buffers) m->release(data);
		frame.retired_buffers.clear();
		for(const auto pipeline : frame.retired_pipelines) m->vk.DestroyPipeline(m->device, pipeline, nullptr);
		frame.retired_pipelines.clear();
		frame.chunk = 0;
		frame.offset = 0;
		check(m->vk.ResetCommandPool(m->device, frame.pool, 0), "reset Vulkan frame pool");
		constexpr std::uint64_t acquire_timeout_ns = 50'000'000;
		const auto result = m->vk.AcquireNextImageKHR(m->device, m->swapchain, acquire_timeout_ns,
			frame.acquired, nullptr, &m->image_index);
		if(result == VK_TIMEOUT) return {};
		if(result == VK_ERROR_OUT_OF_DATE_KHR)
		{
			m->recreate = true;
			return {};
		}
		if(result == VK_SUBOPTIMAL_KHR) m->recreate = true;
		else check(result, "acquire Vulkan swapchain image");
		// The normal frame reuse wait already guarantees the previous samples are complete.
		m->gpu_time = m->read_gpu_time(frame);
		m->current = &frame;
		m->acquire_pending = true;
		m->target_ready = false;
		m->hdr_ready = false;
		m->hdr_active = level_samples.has_value() && m->hdr_pass;
		m->scene_active = scene_samples > 1 && (m->hdr_active ? m->hdr_samples > VK_SAMPLE_COUNT_1_BIT : m->msaa_pass != VK_NULL_HANDLE);
		m->bound_pipeline = 0;
		m->bound_vertex = 0;
		m->bound_index = 0;
		m->bound_texture = 0;
		m->params.extent = {float(m->extent.width), float(m->extent.height)};
		m->begin_commands(frame.command);
		return {int(m->extent.width), int(m->extent.height)};
	}

	std::chrono::nanoseconds vulkan_device::begin_gpu_timer()
	{
		auto& frame = *m->current;
		if(!frame.timestamps) return {};
		m->vk.CmdWriteTimestamp(frame.command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frame.timestamps, 0);
		m->timing = true;
		return m->gpu_time;
	}

	void vulkan_device::end_gpu_timer()
	{
		if(!std::exchange(m->timing, false)) return;
		auto& frame = *m->current;
		m->vk.CmdWriteTimestamp(frame.command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, frame.timestamps, 1);
		frame.timestamps_written = true;
	}

	void vulkan_device::clear_frame(float red, float green, float blue)
	{
		m->clear({{}, m->extent}, red, green, blue);
		m->clear_depth();
	}

	void vulkan_device::clear_depth() { m->clear_depth(); }

	bool vulkan_device::multisampled_scene() const { return m->scene_active; }

	void vulkan_device::resolve_scene()
	{
		if(m->hdr_active)
		{
			m->begin_pass(); // an empty level frame still clears and transitions the float image first
			m->hdr_active = false;
			m->end_pass();
			m->scene_active = false;
			const auto command = m->current->command;
			const auto& colour = m->images[m->image_index].hdr_colour;
			m->transition(command, colour.pixels.handle, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, colour_stage, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
			m->begin_pass();
			m->vk.CmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, m->tone_map_pipeline);
			m->vk.CmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pipeline_layout, 0, 1,
				&colour.descriptor.handle, 0, nullptr);
			m->vk.CmdDraw(command, 3, 1, 0, 0);
			return;
		}
		if(!m->scene_active) return;
		m->end_pass();
		if(m->target_ready)
			m->transition(m->current->command, m->colour_image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, colour_stage, colour_stage, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, colour_access);
		m->scene_active = false;
	}

	void vulkan_device::clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue)
	{
		const int w = int(m->extent.width), h = int(m->extent.height);
		const int left = std::clamp(x, 0, w), right = std::clamp(x + width, 0, w);
		const int top = std::clamp(h - y - height, 0, h), bottom = std::clamp(h - y, 0, h);
		if(right > left && bottom > top)
			m->clear({{left, top}, {std::uint32_t(right - left), std::uint32_t(bottom - top)}}, red, green, blue);
	}

	SDL_Surface* vulkan_device::read_rgba8(drawable_extent size, int shrink) const
	{
		// The copy reads the whole image, so the buffer and the surface take the image's size whatever
		// the caller passed (main.cc passes begin_frame's, which is the same).
		size.width = decltype(size.width)(m->extent.width);
		size.height = decltype(size.height)(m->extent.height);
		// A smaller picture is blitted (linear filter) into a small image first, so only it crosses
		// to the CPU: reading a whole frame out of host-visible memory took ~60 ms a picture.
		VkExtent2D small{m->extent.width / std::uint32_t(std::max(shrink, 1)), m->extent.height / std::uint32_t(std::max(shrink, 1))};
		bool blit = shrink > 1 && small.width >= 1 && small.height >= 1;
		// An HDR frame is float: the blit also turns it into an ordinary picture, glows cut off at white.
		const VkFormat picture = m->output_active ? VK_FORMAT_R8G8B8A8_UNORM : m->target_format;
		if(m->output_active)
		{
			if(!blit) small = m->extent;
			blit = true;
		}
		else if(blit)
		{
			VkFormatProperties properties{};
			m->vk.GetPhysicalDeviceFormatProperties(m->physical, m->target_format, &properties);
			constexpr VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
				VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
			blit = (properties.optimalTilingFeatures & needed) == needed;
		}
		const VkExtent2D full = m->extent;
		if(blit)
		{
			size.width = decltype(size.width)(small.width);
			size.height = decltype(size.height)(small.height);
		}
		auto staging = m->make_buffer(VkDeviceSize(size.width) * size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		state::image shrunk{};
		SDL_Surface* pixels = nullptr;
		try
		{
			m->end_pass();
			const auto command = m->current->command;
			const auto image = m->colour_image();
			constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
			m->transition(command, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				colour_stage, transfer, colour_access, VK_ACCESS_TRANSFER_READ_BIT);
			VkBufferImageCopy copy{};
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			if(blit)
			{
				shrunk = m->make_image(picture, small, 1,
					VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
				m->transition(command, shrunk.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					transfer, transfer, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
				VkImageBlit region{};
				region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
				region.srcOffsets[1] = {std::int32_t(full.width), std::int32_t(full.height), 1};
				region.dstOffsets[1] = {std::int32_t(small.width), std::int32_t(small.height), 1};
				m->vk.CmdBlitImage(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shrunk.handle,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
					small.width == full.width && small.height == full.height ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
				m->transition(command, shrunk.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					transfer, transfer, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
				copy.imageExtent = {small.width, small.height, 1};
				m->vk.CmdCopyImageToBuffer(command, shrunk.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.handle, 1, &copy);
			}
			else
			{
				copy.imageExtent = {m->extent.width, m->extent.height, 1};
				m->vk.CmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.handle, 1, &copy);
			}
			auto host = vk_info<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
			host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			host.buffer = staging.handle;
			host.size = VK_WHOLE_SIZE;
			m->vk.CmdPipelineBarrier(command, transfer, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host, 0, nullptr);
			m->transition(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				transfer, colour_stage, VK_ACCESS_TRANSFER_READ_BIT, colour_access);
			m->submit(false);
			m->wait(m->current->complete);
			m->release(m->current->uploads);
			if(!staging.coherent)
			{
				auto range = vk_info<VkMappedMemoryRange>(VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE);
				range.memory = staging.memory;
				range.size = VK_WHOLE_SIZE;
				check(m->vk.InvalidateMappedMemoryRanges(m->device, 1, &range), "invalidate Vulkan screenshot memory");
			}
			// Resume the same target with LOAD, so the profiler and recording marker can follow the read.
			check(m->vk.ResetCommandPool(m->device, m->current->pool, 0), "reset Vulkan capture commands");
			m->begin_commands(command);
			pixels = SDL_CreateSurface(size.width, size.height, SDL_PIXELFORMAT_RGBA32);
			if(pixels)
			{
				const bool bgra = picture == VK_FORMAT_B8G8R8A8_UNORM;
				const auto* source = static_cast<const std::uint8_t*>(staging.mapped);
				for(int y = 0; y < size.height; ++y)
				{
					auto* row = static_cast<std::uint8_t*>(pixels->pixels) + std::size_t(y) * pixels->pitch;
					std::memcpy(row, source + std::size_t(y) * size.width * 4, std::size_t(size.width) * 4);
					if(bgra)
						for(int x = 0; x < size.width; ++x) std::swap(row[4 * x], row[4 * x + 2]);
				}
			}
		}
		catch(...)
		{
			m->release(staging);
			m->release(shrunk);
			throw;
		}
		m->release(staging);
		m->release(shrunk);
		return pixels;
	}

	void vulkan_device::present() const
	{
		m->end_pass();
		const auto command = m->current->command;
		const auto& image = m->images[m->image_index];
		if(m->output_active)
		{
			m->transition(command, image.intermediate.handle, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, colour_stage, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
			m->transition(command, image.present_image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				colour_stage, colour_stage, 0, colour_access);
			auto pass = vk_info<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
			pass.renderPass = m->output_pass;
			pass.framebuffer = image.output_framebuffer;
			pass.renderArea.extent = m->extent;
			VkClearValue clears[2]{};
			clears[1].depthStencil.depth = 1.0f;
			pass.clearValueCount = 2;
			pass.pClearValues = clears;
			m->vk.CmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
			const VkViewport viewport{0, 0, float(m->extent.width), float(m->extent.height), 0, 1};
			m->vk.CmdSetViewport(command, 0, 1, &viewport);
			m->vk.CmdSetScissor(command, 0, 1, &pass.renderArea);
			m->vk.CmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, m->output_pipeline);
			m->vk.CmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pipeline_layout, 0, 1,
				&image.composed.descriptor.handle, 0, nullptr);
			const output_parameters output{{m->output_white, m->output_headroom, m->output_hdr10 ? 1.0f : 0.0f, m->output_strength}, m->output_matrix};
			m->vk.CmdPushConstants(command, m->pipeline_layout, draw_stages, 0, sizeof(output), &output);
			m->vk.CmdDraw(command, 3, 1, 0, 0);
			m->vk.CmdEndRenderPass(command);
			m->transition(command, image.present_image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				colour_stage, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, colour_access, 0);
		}
		else if(m->intermediate)
		{
			constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
			m->transition(command, image.intermediate.handle, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, colour_stage, transfer, colour_access, VK_ACCESS_TRANSFER_READ_BIT);
			m->transition(command, image.present_image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				transfer, transfer, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
			VkImageCopy copy{};
			copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			copy.extent = {m->extent.width, m->extent.height, 1};
			m->vk.CmdCopyImage(command, image.intermediate.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				image.present_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
			m->transition(command, image.present_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				transfer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
		}
		else
			m->transition(command, image.present_image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				colour_stage, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, colour_access, 0);

		m->submit(true);
		auto info = vk_info<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
		info.waitSemaphoreCount = 1;
		info.pWaitSemaphores = &image.rendered;
		info.swapchainCount = 1;
		info.pSwapchains = &m->swapchain;
		info.pImageIndices = &m->image_index;
		const auto result = m->vk.QueuePresentKHR(m->present_queue, &info);
		m->current = nullptr;
		m->next_frame = (m->next_frame + 1) % m->frames.size();
		if(result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR) m->recreate = true;
		else check(result, "present Vulkan swapchain image");
	}

	void vulkan_device::prepare_shader(shader_id shader)
	{
		if(shader >= shader_id::count)
			throw render_device_error("invalid Vulkan shader");
	}

	vertex_buffer_handle vulkan_device::create_vertex_buffer() const { return vertex_buffer_handle(m->next_handle++); }

	vertex_layout_handle vulkan_device::create_vertex_layout(vertex_buffer_handle buffer, std::size_t stride,
		std::span<const vertex_attribute> attributes)
	{
		const auto id = m->next_handle++;
		auto& layout = m->layouts[id];
		layout.buffer = buffer.m_name;
		layout.stride = std::uint32_t(stride);
		constexpr VkFormat formats[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT,
			VK_FORMAT_R32G32B32A32_SFLOAT};
		for(const auto& a : attributes)
		{
			if(a.components < 1 || a.components > 4)
				throw render_device_error("unsupported Vulkan vertex attribute");
			layout.attributes.push_back({a.location, 0, formats[a.components - 1], std::uint32_t(a.offset)});
		}
		return vertex_layout_handle(id);
	}

	void vulkan_device::destroy_vertex_layout(vertex_layout_handle layout)
	{
		if(!m->layouts.erase(layout.m_name)) return;
		if(!m->current && !device_lost) m->vk.DeviceWaitIdle(m->device);
		std::erase_if(m->pipelines, [&](const auto& entry) {
			const auto& pipeline = entry.second;
			if(pipeline.desc.layout != layout) return false;
			for(const auto handle : pipeline.handles) m->retire(handle);
			m->retire(pipeline.hdr_handle);
			return true;
		});
	}

	pipeline_handle vulkan_device::create_pipeline(const pipeline_desc& desc)
	{
		prepare_shader(desc.shader);
		for(const auto& [id, pipeline] : m->pipelines)
			if(pipeline.desc == desc) return pipeline_handle(id);
		const auto id = m->next_handle++;
		m->pipelines.emplace(id, state::pipeline{desc});
		return pipeline_handle(id);
	}

	void vulkan_device::bind_pipeline(pipeline_handle pipeline, blend_submission)
	{
		m->bound_pipeline = pipeline.m_name;
	}

	void vulkan_device::set_quad_rect(const glm::vec4& rect) const { m->params.rect = {rect.x, rect.y, rect.z, rect.w}; }
	void vulkan_device::set_loading_extent(const glm::vec2& size) const { m->params.extent = {size.x, size.y}; }

	texture_handle vulkan_device::create_texture(rgba8_image base, texture_sampler sampler,
		std::span<const rgba8_image> mips) const
	{
		const auto id = m->next_handle++;
		const auto entry = m->textures.try_emplace(id).first;
		try
		{
			entry->second = m->make_texture(base, sampler, mips);
		}
		catch(...)
		{
			m->textures.erase(entry);
			throw;
		}
		return texture_handle(id);
	}

	void vulkan_device::destroy_texture(texture_handle texture) const
	{
		const auto found = m->textures.find(texture.m_name);
		if(found == m->textures.end()) return;
		m->retire(found->second);
		m->textures.erase(found);
	}

	void vulkan_device::bind_texture(texture_handle texture) const { m->bound_texture = texture.m_name; }
	void vulkan_device::bind_vertex_buffer(vertex_buffer_handle buffer) const { m->bound_vertex = buffer.m_name; }

	void vulkan_device::set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const
	{
		auto& active = m->textures.at(texture.m_name);
		if(active.sampling.u == u && active.sampling.v == v) return;
		state::texture replacement{};
		replacement.sampling = active.sampling;
		replacement.sampling.u = u;
		replacement.sampling.v = v;
		replacement.levels = active.levels;
		replacement.upload_batch = active.upload_batch;
		try
		{
			m->create_sampling(replacement, active.pixels.view);
		}
		catch(...)
		{
			m->release(replacement);
			throw;
		}
		replacement.pixels = std::exchange(active.pixels, {});
		m->retire(active);
		active = replacement;
	}

	void vulkan_device::destroy_vertex_buffer(vertex_buffer_handle buffer) const
	{
		if(auto found = m->static_vertices.find(buffer.m_name); found != m->static_vertices.end())
		{
			m->retire(found->second);
			m->static_vertices.erase(found);
		}
		if(m->current) m->current->vertices.erase(buffer.m_name);
	}

	index_buffer_handle vulkan_device::create_index_buffer() const { return index_buffer_handle(m->next_handle++); }

	void vulkan_device::destroy_index_buffer(index_buffer_handle buffer) const
	{
		if(m->current) m->current->indices.erase(buffer.m_name);
	}

	void vulkan_device::bind_index_buffer(index_buffer_handle buffer) const { m->bound_index = buffer.m_name; }

	void vulkan_device::set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const
	{
		if(bytes.empty()) return;
		if(usage == buffer_usage::stream_draw)
		{
			m->current->vertices[m->bound_vertex] = m->stream(bytes);
			return;
		}
		auto& target = m->static_vertices[m->bound_vertex];
		auto data = m->make_buffer(bytes.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		std::memcpy(data.mapped, bytes.data(), bytes.size());
		m->flush(data);
		if(target.handle) m->retire(target);
		target = data;
	}

	void vulkan_device::override_vertex_range(std::size_t offset, std::span<const std::byte> bytes, bool restore) const
	{
		auto& frame = *m->current;
		if(restore)
		{
			frame.overridden_buffer = 0;
			return;
		}
		assert(!frame.overridden_buffer);
		frame.overridden_vertices = {m->stream(bytes), offset};
		frame.overridden_buffer = m->bound_vertex;
	}

	void vulkan_device::stream_indices(std::span<const std::uint32_t> indices) const
	{
		if(!indices.empty()) m->current->indices[m->bound_index] = m->stream(std::as_bytes(indices));
	}

	int vulkan_device::state::bind_draw()
	{
		begin_pass();
		const auto command = current->command;
		auto& pipeline = pipelines.at(bound_pipeline);
		const auto pass_samples = hdr_active ? hdr_samples : scene_active ? samples : VK_SAMPLE_COUNT_1_BIT;
		const auto sample_index = std::countr_zero(unsigned(pass_samples));
		auto& handle = hdr_active ? pipeline.hdr_handle : pipeline.handles[sample_index];
		if(!handle)
			handle = make_pipeline(pipeline.desc, pass_samples, hdr_active ? hdr_pass : scene_active ? msaa_pass : render_pass);
		vk.CmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, handle);
		const auto descriptor = textures.at(bound_texture).descriptor.handle;
		vk.CmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &descriptor, 0, nullptr);
		if(pipeline.desc.shader == shader_id::level)
		{
			level_draw.alpha_to_coverage = scene_active && pipeline.desc.raster.alpha_to_coverage;
			bind_uniforms();
		}
		else
			vk.CmdPushConstants(command, pipeline_layout, draw_stages, 0, sizeof(draw_parameters), &params);

		const auto& layout = layouts.at(pipeline.desc.layout.m_name);
		if(!layout.buffer) return 0;
		slice vertices;
		int first_vertex = 0;
		if(current->overridden_buffer == layout.buffer)
		{
			const auto& patch = current->overridden_vertices;
			vertices = patch.data;
			assert(patch.byte_offset % layout.stride == 0);
			first_vertex = int(patch.byte_offset / layout.stride);
		}
		else if(const auto streamed = current->vertices.find(layout.buffer); streamed != current->vertices.end())
			vertices = streamed->second;
		else
			vertices.handle = static_vertices.at(layout.buffer).handle;
		vk.CmdBindVertexBuffers(command, 0, 1, &vertices.handle, &vertices.offset);
		return first_vertex;
	}

	void vulkan_device::draw(int first_vertex, int count) const
	{
		if(!m->bound_texture || count <= 0) return;
		const int base = m->bind_draw();
		assert(first_vertex >= base);
		m->vk.CmdDraw(m->current->command, std::uint32_t(count), 1, std::uint32_t(first_vertex - base), 0);
	}

	void vulkan_device::draw_indexed_triangles(std::size_t first_index, int count) const
	{
		if(!m->bound_texture || count <= 0) return;
		const int base = m->bind_draw();
		const auto command = m->current->command;
		const auto data = m->current->indices.at(m->bound_index);
		m->vk.CmdBindIndexBuffer(command, data.handle, data.offset, VK_INDEX_TYPE_UINT32);
		m->vk.CmdDrawIndexed(command, std::uint32_t(count), 1, std::uint32_t(first_index), -base, 0);
	}

	void vulkan_device::set_level_additive(float value) const { m->level_draw.additive = value; }
	void vulkan_device::set_level_alpha_cut(float value) const { m->level_draw.alpha_cut = value; }
	void vulkan_device::set_level_angular_sky(float value) const { m->level_draw.angular_sky = value; }
	void vulkan_device::set_level_camera(const glm::vec3& value) const { m->level_view.camera = glm::vec4(value, 0.0f); }
	void vulkan_device::set_level_camera_forward(const glm::vec3& value) const { m->level_view.camera_forward = glm::vec4(value, 0.0f); }
	void vulkan_device::set_level_edge_clamp(float value) const { m->level_draw.edge_clamp = value; }
	void vulkan_device::set_level_falls(const glm::vec4& value) const { m->level_draw.falls = value; }
	void vulkan_device::set_level_falls_second(const glm::vec4& value) const { m->level_draw.falls_second = value; }
	void vulkan_device::set_level_beams(const glm::vec4& info, const glm::vec4& color, const std::array<glm::vec4, 8>& a, const std::array<glm::vec4, 8>& b) const
	{
		m->level_draw.beam_info = info;
		m->level_draw.beam_color = color;
		m->level_draw.beam_a = a;
		m->level_draw.beam_b = b;
	}
	void vulkan_device::set_level_mist(const glm::vec4& color, const glm::vec4& fog, const glm::vec4& low, const glm::vec4& high) const
	{
		m->level_draw.mist_color = color;
		m->level_draw.mist = fog;
		m->level_draw.mist_min = low;
		m->level_draw.mist_max = high;
	}
	void vulkan_device::set_level_fog(const glm::vec4& value) const { m->level_draw.fog = value; }
	void vulkan_device::set_level_fog_color(const glm::vec4& value) const { m->level_draw.fog_color = value; }
	void vulkan_device::set_level_fog_infinite(float value) const { m->level_view.fog_infinite = value; }
	void vulkan_device::set_level_fog_model(const glm::mat4& value) const { m->level_draw.fog_model = value; }
	void vulkan_device::set_level_lake(const glm::vec2& value) const { m->level_draw.lake = value; }
	void vulkan_device::set_level_light_alpha(float value) const { m->level_draw.light_alpha = value; }
	void vulkan_device::set_level_lighting(level_lighting value) const { m->level_draw.lighting = int(value); }
	void vulkan_device::set_level_lightning(float value) const { m->level_draw.lightning = value; }
	void vulkan_device::set_level_luminosity(float value) const { m->level_view.luminosity = value; }
	void vulkan_device::set_level_material_ambient(const glm::vec4& value) const { m->level_draw.material_ambient = value; }
	void vulkan_device::set_level_material_diffuse(const glm::vec4& value) const { m->level_draw.material_diffuse = value; }
	void vulkan_device::set_level_model(const glm::mat4& value) const { m->level_draw.model = value; }
	void vulkan_device::set_level_part_alpha(float value) const { m->level_draw.part_alpha = value; }
	void vulkan_device::set_level_sharpen(float value) const { m->level_draw.sharpen = value; }
	void vulkan_device::set_level_sky_eye(const glm::vec3& value) const { m->level_view.sky_eye = glm::vec4(value, 0.0f); }
	void vulkan_device::set_level_sky_haze(float value) const { m->level_draw.sky_haze = value; }
	void vulkan_device::set_level_sky_haze_color(const glm::vec3& value) const { m->level_draw.sky_haze_color = glm::vec4(value, 0.0f); }
	void vulkan_device::set_level_star_floor(const glm::vec2& value) const { m->level_draw.star_floor = value; }
	void vulkan_device::set_level_swirl(const glm::vec2& value) const { m->level_draw.swirl = value; }
	void vulkan_device::set_level_twinkle(float value) const { m->level_draw.twinkle = value; }
	void vulkan_device::set_level_uv_offset(const glm::vec2& value) const { m->level_draw.uv_offset = value; }
	void vulkan_device::set_level_view_projection(const glm::mat4& value) const { m->level_view.view_projection = value; }
	void vulkan_device::set_level_well(const glm::vec4& value) const { m->level_draw.well = value; }

	void vulkan_device::set_level_lights(const level_light_parameters& lights) const
	{
		auto& draw = m->level_draw;
		draw.sharpen = lights.sharpen ? 1.0f : 0.0f;
		draw.light_count = lights.count;
		for(int i = 0; i < lights.count; ++i)
		{
			draw.light_kind[i].x = lights.kind[i];
			draw.light_vector[i] = glm::vec4(lights.vector[i], 0.0f);
			draw.light_color[i] = lights.color[i];
			draw.light_range[i] = glm::vec4(lights.range[i], 0.0f, 0.0f);
		}
	}
}
#endif
