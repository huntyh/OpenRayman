// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/vulkan_device.h>

#if OPENRAYMAN_VULKAN
#define VK_NO_PROTOTYPES
#include <renderer/vulkan_surface.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

#include "browser_frag.h"
#include "image_frag.h"
#include "image_vert.h"
#include "profiler_frag.h"
#include "quad_vert.h"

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
		X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(GetPhysicalDeviceFormatProperties) X(GetPhysicalDeviceMemoryProperties) \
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
		X(CmdPushConstants) X(CmdBindVertexBuffers) X(CmdDraw) X(CmdCopyBufferToImage) \
		X(CmdCopyImageToBuffer) X(CmdCopyImage)
		template<class T>
		T vk_info(VkStructureType type)
		{
			T result{};
			result.sType = type;
			return result;
		}

		void check(VkResult result, const char* operation)
		{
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

		constexpr auto draw_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
		constexpr auto colour_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		constexpr auto colour_access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	}

	struct vulkan_device::state
	{
		struct buffer
		{
			VkBuffer handle{};
			VkDeviceMemory memory{};
			void* mapped{};
			VkDeviceSize size{};
			bool coherent{};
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
			VkDescriptorSet descriptor{};
		};
		struct slice
		{
			VkBuffer handle{};
			VkDeviceSize offset{};
		};
		struct frame
		{
			VkCommandPool pool{};
			VkCommandBuffer command{};
			VkSemaphore acquired{};
			VkFence complete{};
			std::vector<buffer> arena;
			std::size_t chunk{};
			VkDeviceSize offset{};
			std::map<std::uint32_t, slice> vertices;
			std::vector<texture> retired;
		};
		struct swap_image
		{
			VkImage present_image{};
			VkImageView present_view{};
			image intermediate;
			VkFramebuffer framebuffer{};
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
			VkPipeline handle{};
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
		VkDevice device{};
		std::uint32_t graphics_family{}, present_family{};
		VkQueue graphics{}, present_queue{};

		std::array<frame, 2> frames;
		std::size_t next_frame{};
		frame* current{};
		VkCommandPool upload_pool{};
		VkCommandBuffer upload_command{};
		VkFence upload_complete{};

		VkSwapchainKHR swapchain{};
		VkExtent2D extent{};
		drawable_extent window_size{};
		VkFormat target_format = VK_FORMAT_UNDEFINED;
		VkRenderPass render_pass{};
		std::vector<swap_image> images;
		std::uint32_t image_index{};
		bool intermediate{}, recreate = true, in_pass{}, acquire_pending{}, target_ready{};
		vsync_mode vsync = vsync_mode::on;

		VkDescriptorSetLayout texture_layout{};
		VkDescriptorPool descriptors{};
		VkPipelineLayout pipeline_layout{};
		std::array<VkShaderModule, 5> modules{};
		std::map<std::uint32_t, texture> textures;
		std::map<std::uint32_t, layout> layouts;
		std::map<std::uint32_t, pipeline> pipelines;
		std::uint32_t next_handle = 1;
		std::uint32_t bound_texture{}, bound_vertex{}, bound_pipeline{};
		draw_parameters params;

		~state();
		void init(const char* title, int width, int height);
		void create_instance();
		void create_device();
		void create_resources();
		bool rebuild(drawable_extent size);
		void release_swapchain();
		void release_pipelines();
		void create_render_pass();
		VkPipeline make_pipeline(const pipeline_desc& desc);
		VkShaderModule make_shader(std::span<const std::uint32_t> words);
		VkImage colour_image() const;
		void begin_pass();
		void end_pass();
		void clear(VkRect2D rect, float red, float green, float blue);
		void begin_commands(VkCommandBuffer command);
		void submit(bool present);
		void wait(VkFence fence);
		void command_pool(VkCommandPool& pool, VkCommandBuffer& command);
		VkSemaphore semaphore();
		VkFence fence(VkFenceCreateFlags flags = 0);
		void transition(VkCommandBuffer command, VkImage pixels, VkImageLayout old_layout, VkImageLayout new_layout,
			VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags previous, VkAccessFlags next,
			std::uint32_t levels = 1);
		std::uint32_t memory_type(std::uint32_t mask, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const;
		buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage);
		void release(buffer& data);
		void flush(const buffer& data);
		image make_image(VkFormat format, VkExtent2D size, std::uint32_t levels, VkImageUsageFlags usage);
		VkImageView view(VkImage handle, VkFormat format, std::uint32_t levels);
		void release(image& pixels);
		void release(texture& tex);
		slice stream(std::span<const std::byte> bytes);
		texture make_texture(rgba8_image base, texture_sampler sampler, std::span<const rgba8_image> mips);
	};


	vulkan_device::state::~state()
	{
		if(device)
		{
			if(vk.DeviceWaitIdle) vk.DeviceWaitIdle(device);
			release_swapchain();
			release_pipelines();
			for(auto& [id, tex] : textures) release(tex);
			for(auto& frame : frames)
			{
				for(auto& tex : frame.retired) release(tex);
				for(auto& chunk : frame.arena) release(chunk);
				if(frame.complete) vk.DestroyFence(device, frame.complete, nullptr);
				if(frame.acquired) vk.DestroySemaphore(device, frame.acquired, nullptr);
				if(frame.pool) vk.DestroyCommandPool(device, frame.pool, nullptr);
			}
			if(upload_complete) vk.DestroyFence(device, upload_complete, nullptr);
			if(upload_pool) vk.DestroyCommandPool(device, upload_pool, nullptr);
			for(const auto module : modules)
				if(module) vk.DestroyShaderModule(device, module, nullptr);
			if(descriptors) vk.DestroyDescriptorPool(device, descriptors, nullptr);
			if(pipeline_layout) vk.DestroyPipelineLayout(device, pipeline_layout, nullptr);
			if(texture_layout) vk.DestroyDescriptorSetLayout(device, texture_layout, nullptr);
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
			const int score = 1 + (draw_family == show_family ? 2 : 0) +
				(properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 1 : 0);
			if(score > best)
			{
				best = score;
				physical = adapter;
				selected = properties;
				graphics_family = draw_family;
				present_family = show_family;
			}
		}
		if(!physical)
			throw render_device_error("no Vulkan 1.1 device with graphics, presentation and a capturable RGBA8 target");
		vk.GetPhysicalDeviceMemoryProperties(physical, &memory);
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
			command_pool(frame.pool, frame.command);
			frame.acquired = semaphore();
			frame.complete = fence(VK_FENCE_CREATE_SIGNALED_BIT);
		}
		command_pool(upload_pool, upload_command);
		upload_complete = fence();
		const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
			VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
		auto layout = vk_info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
		layout.bindingCount = 1;
		layout.pBindings = &binding;
		check(vk.CreateDescriptorSetLayout(device, &layout, nullptr, &texture_layout), "create Vulkan texture layout");
		const VkPushConstantRange constants{draw_stages, 0, sizeof(draw_parameters)};
		auto pipeline_info = vk_info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
		pipeline_info.setLayoutCount = 1;
		pipeline_info.pSetLayouts = &texture_layout;
		pipeline_info.pushConstantRangeCount = 1;
		pipeline_info.pPushConstantRanges = &constants;
		check(vk.CreatePipelineLayout(device, &pipeline_info, nullptr, &pipeline_layout), "create Vulkan pipeline layout");
		const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512};
		auto pool = vk_info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
		pool.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
		pool.maxSets = size.descriptorCount;
		pool.poolSizeCount = 1;
		pool.pPoolSizes = &size;
		check(vk.CreateDescriptorPool(device, &pool, nullptr, &descriptors), "create Vulkan descriptor pool");
		modules[0] = make_shader(quad_vert);
		modules[1] = make_shader(browser_frag);
		modules[2] = make_shader(profiler_frag);
		modules[3] = make_shader(image_vert);
		modules[4] = make_shader(image_frag);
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


	bool vulkan_device::state::rebuild(drawable_extent size)
	{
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
		const auto target = vulkan::choose_colour_target(formats, caps.supportedUsageFlags);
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
		intermediate = target->intermediate();
		window_size = size;

		auto info = vk_info<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
		info.surface = surface;
		info.minImageCount = caps.maxImageCount ? std::min(caps.minImageCount + 1, caps.maxImageCount) : caps.minImageCount + 1;
		info.imageFormat = target->surface;
		info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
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
		check(result, "create Vulkan swapchain");
		if(!render_pass) create_render_pass();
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
					VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
			else
				image.present_view = view(image.present_image, target_format, 1);
			const VkImageView attachment = intermediate ? image.intermediate.view : image.present_view;
			auto fb = vk_info<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
			fb.renderPass = render_pass;
			fb.attachmentCount = 1;
			fb.pAttachments = &attachment;
			fb.width = extent.width;
			fb.height = extent.height;
			fb.layers = 1;
			check(vk.CreateFramebuffer(device, &fb, nullptr, &image.framebuffer), "create Vulkan framebuffer");
		}
		for(auto& [id, pipeline] : pipelines)
			if(!pipeline.handle) pipeline.handle = make_pipeline(pipeline.desc);
		recreate = false;
		const char* name = mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE" :
			mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? "FIFO_RELAXED" : "FIFO";
		SDL_Log("Vulkan vsync %s: %s, %ux%u, %s colour target", vsync_name(vsync), name,
			extent.width, extent.height, intermediate ? "intermediate UNORM" : "swapchain UNORM");
		return true;
	}

	void vulkan_device::state::create_render_pass()
	{
		VkAttachmentDescription colour{};
		colour.format = target_format;
		colour.samples = VK_SAMPLE_COUNT_1_BIT;
		colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		colour.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		colour.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		colour.initialLayout = colour.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		const VkAttachmentReference attachment{0, colour.initialLayout};
		VkSubpassDescription subpass{};
		subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass.colorAttachmentCount = 1;
		subpass.pColorAttachments = &attachment;
		auto info = vk_info<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
		info.attachmentCount = 1;
		info.pAttachments = &colour;
		info.subpassCount = 1;
		info.pSubpasses = &subpass;
		check(vk.CreateRenderPass(device, &info, nullptr, &render_pass), "create Vulkan render pass");
	}

	void vulkan_device::state::release_swapchain()
	{
		for(auto& image : images)
		{
			if(image.framebuffer) vk.DestroyFramebuffer(device, image.framebuffer, nullptr);
			if(image.rendered) vk.DestroySemaphore(device, image.rendered, nullptr);
			if(image.present_view) vk.DestroyImageView(device, image.present_view, nullptr);
			release(image.intermediate);
		}
		images.clear();
		if(swapchain) vk.DestroySwapchainKHR(device, std::exchange(swapchain, {}), nullptr);
	}

	void vulkan_device::state::release_pipelines()
	{
		for(auto& [id, pipeline] : pipelines)
			if(pipeline.handle) vk.DestroyPipeline(device, std::exchange(pipeline.handle, {}), nullptr);
		if(render_pass) vk.DestroyRenderPass(device, std::exchange(render_pass, {}), nullptr);
	}

	VkPipeline vulkan_device::state::make_pipeline(const pipeline_desc& desc)
	{
		const bool quad = desc.shader == shader_id::browser || desc.shader == shader_id::profiler;
		const VkBool32 variant = desc.shader == shader_id::browser || desc.shader == shader_id::dialog;
		const VkSpecializationMapEntry entry{0, 0, sizeof(variant)};
		const VkSpecializationInfo specialize{1, &entry, sizeof(variant), &variant};
		std::array stages = {
			vk_info<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO),
			vk_info<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO)};
		stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		stages[0].module = modules[quad ? 0 : 3];
		stages[0].pSpecializationInfo = &specialize;
		stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		stages[1].module = modules[desc.shader == shader_id::browser ? 1 : desc.shader == shader_id::profiler ? 2 : 4];
		for(auto& stage : stages) stage.pName = "main";

		const auto& layout = layouts.at(desc.layout.m_name);
		const VkVertexInputBindingDescription binding{0, layout.stride, VK_VERTEX_INPUT_RATE_VERTEX};
		auto vertices = vk_info<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
		vertices.vertexBindingDescriptionCount = layout.buffer ? 1 : 0;
		vertices.pVertexBindingDescriptions = &binding;
		vertices.vertexAttributeDescriptionCount = std::uint32_t(layout.attributes.size());
		vertices.pVertexAttributeDescriptions = layout.attributes.data();
		auto assembly = vk_info<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
		assembly.topology = desc.topology == primitive::triangles ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST :
			VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
		auto viewport = vk_info<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
		viewport.viewportCount = viewport.scissorCount = 1;
		auto raster = vk_info<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
		raster.polygonMode = VK_POLYGON_MODE_FILL;
		raster.lineWidth = 1.0f;
		auto samples = vk_info<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
		samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineColorBlendAttachmentState attachment{};
		if(desc.raster.colour_write)
			attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
				VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		attachment.blendEnable = desc.raster.blend != pipeline_blend::opaque;
		attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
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
		info.pMultisampleState = &samples;
		info.pColorBlendState = &blend;
		info.pDynamicState = &dynamic;
		info.layout = pipeline_layout;
		info.renderPass = render_pass;
		VkPipeline result{};
		check(vk.CreateGraphicsPipelines(device, nullptr, 1, &info, nullptr, &result), "create Vulkan 2D pipeline");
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
		if(!target_ready)
		{
			transition(command, colour_image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				colour_stage, colour_stage, 0, colour_access);
			target_ready = true;
		}
		auto info = vk_info<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
		info.renderPass = render_pass;
		info.framebuffer = images[image_index].framebuffer;
		info.renderArea.extent = extent;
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
		check(vk.EndCommandBuffer(frame.command), "end Vulkan frame commands");
		if(!frame.vertices.empty())
			for(std::size_t i = 0; i <= frame.chunk; ++i) flush(frame.arena[i]);
		check(vk.ResetFences(device, 1, &frame.complete), "reset Vulkan frame fence");
		const VkPipelineStageFlags wait_stage = intermediate ? colour_stage | VK_PIPELINE_STAGE_TRANSFER_BIT : colour_stage;
		auto info = vk_info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
		info.waitSemaphoreCount = acquire_pending ? 1 : 0;
		info.pWaitSemaphores = &frame.acquired;
		info.pWaitDstStageMask = &wait_stage;
		info.commandBufferCount = 1;
		info.pCommandBuffers = &frame.command;
		info.signalSemaphoreCount = present ? 1 : 0;
		info.pSignalSemaphores = &images[image_index].rendered;
		check(vk.QueueSubmit(graphics, 1, &info, frame.complete), "submit Vulkan frame");
		acquire_pending = false;
	}

	void vulkan_device::state::wait(VkFence fence)
	{
		check(vk.WaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "wait for Vulkan fence");
	}

	void vulkan_device::state::command_pool(VkCommandPool& pool, VkCommandBuffer& command)
	{
		auto info = vk_info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
		info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
		info.queueFamilyIndex = graphics_family;
		check(vk.CreateCommandPool(device, &info, nullptr, &pool), "create Vulkan command pool");
		auto allocate = vk_info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
		allocate.commandPool = pool;
		allocate.commandBufferCount = 1;
		allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		check(vk.AllocateCommandBuffers(device, &allocate, &command), "allocate Vulkan command buffer");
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
		std::uint32_t levels, VkImageUsageFlags usage)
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
			info.samples = VK_SAMPLE_COUNT_1_BIT;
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
			result.view = view(result.handle, format, levels);
		}
		catch(...)
		{
			release(result);
			throw;
		}
		return result;
	}

	VkImageView vulkan_device::state::view(VkImage handle, VkFormat format, std::uint32_t levels)
	{
		VkImageView result{};
		auto info = vk_info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
		info.image = handle;
		info.viewType = VK_IMAGE_VIEW_TYPE_2D;
		info.format = format;
		info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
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
		if(tex.descriptor) vk.FreeDescriptorSets(device, descriptors, 1, &tex.descriptor);
		if(tex.sampler) vk.DestroySampler(device, tex.sampler, nullptr);
		release(tex.pixels);
		tex = {};
	}

	vulkan_device::state::slice vulkan_device::state::stream(std::span<const std::byte> bytes)
	{
		auto& frame = *current;
		const VkDeviceSize aligned = (bytes.size() + 3) & ~VkDeviceSize(3);
		for(; frame.chunk < frame.arena.size(); ++frame.chunk, frame.offset = 0)
			if(frame.arena[frame.chunk].size - frame.offset >= aligned) break;
		if(frame.chunk == frame.arena.size())
		{
			// Grow in separate chunks so already recorded vertex bindings remain valid.
			frame.arena.emplace_back();
			frame.arena.back() = make_buffer(std::max<VkDeviceSize>(65536, aligned), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		}
		const auto& chunk = frame.arena[frame.chunk];
		const slice result{chunk.handle, frame.offset};
		std::memcpy(static_cast<std::byte*>(chunk.mapped) + frame.offset, bytes.data(), bytes.size());
		frame.offset += aligned;
		return result;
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

		auto staging = make_buffer(total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
		texture result{};
		try
		{
			const auto count = std::uint32_t(levels.size());
			result.pixels = make_image(VK_FORMAT_R8G8B8A8_UNORM, {base.width, base.height}, count,
				VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
			for(std::size_t i = 0; i < levels.size(); ++i)
				std::memcpy(static_cast<std::byte*>(staging.mapped) + copies[i].bufferOffset,
					levels[i].pixels.data(), levels[i].pixels.size());
			flush(staging);
			check(vk.ResetCommandPool(device, upload_pool, 0), "reset Vulkan texture upload pool");
			begin_commands(upload_command);
			transition(upload_command, result.pixels.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT, count);
			vk.CmdCopyBufferToImage(upload_command, staging.handle, result.pixels.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				count, copies.data());
			transition(upload_command, result.pixels.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, count);
			check(vk.EndCommandBuffer(upload_command), "end Vulkan texture upload");
			check(vk.ResetFences(device, 1, &upload_complete), "reset Vulkan upload fence");
			auto submit = vk_info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
			submit.commandBufferCount = 1;
			submit.pCommandBuffers = &upload_command;
			check(vk.QueueSubmit(graphics, 1, &submit, upload_complete), "submit Vulkan texture upload");
			wait(upload_complete);

			auto sampling = vk_info<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
			sampling.magFilter = sampler.mag == texture_mag_filter::nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
			sampling.minFilter = VK_FILTER_LINEAR;
			sampling.mipmapMode = sampler.min == texture_min_filter::trilinear ? VK_SAMPLER_MIPMAP_MODE_LINEAR :
				VK_SAMPLER_MIPMAP_MODE_NEAREST;
			sampling.maxLod = sampler.min == texture_min_filter::trilinear ? float(count - 1) : 0.25f;
			sampling.addressModeU = addressing(sampler.u);
			sampling.addressModeV = addressing(sampler.v);
			sampling.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			sampling.anisotropyEnable = sampler.anisotropic && anisotropy > 1.0f;
			sampling.maxAnisotropy = anisotropy;
			check(vk.CreateSampler(device, &sampling, nullptr, &result.sampler), "create Vulkan sampler");
			auto allocate = vk_info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
			allocate.descriptorPool = descriptors;
			allocate.descriptorSetCount = 1;
			allocate.pSetLayouts = &texture_layout;
			check(vk.AllocateDescriptorSets(device, &allocate, &result.descriptor), "allocate Vulkan texture descriptor");
			const VkDescriptorImageInfo image{result.sampler, result.pixels.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			auto write = vk_info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
			write.dstSet = result.descriptor;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			write.pImageInfo = &image;
			vk.UpdateDescriptorSets(device, 1, &write, 0, nullptr);
		}
		catch(...)
		{
			release(staging);
			release(result);
			throw;
		}
		release(staging);
		return result;
	}


	vulkan_device::vulkan_device() : m(std::make_unique<state>()) {}
	vulkan_device::~vulkan_device() = default;

	void vulkan_device::open(const char* title, int width, int height, vsync_mode mode)
	{
		m->vsync = mode;
		m->init(title, width, height);
		const auto size = drawable_size();
		if(size.width > 0 && size.height > 0)
			m->rebuild(size);
	}

	SDL_Window* vulkan_device::window() const { return m->window; }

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

	drawable_extent vulkan_device::begin_frame(int)
	{
		const auto size = drawable_size();
		if((SDL_GetWindowFlags(m->window) & SDL_WINDOW_MINIMIZED) || size.width <= 0 || size.height <= 0)
			return {};
		if(m->recreate || size.width != m->window_size.width || size.height != m->window_size.height)
			if(!m->rebuild(size)) return {};
		auto& frame = m->frames[m->next_frame];
		m->wait(frame.complete);
		for(auto& tex : frame.retired) m->release(tex);
		frame.retired.clear();
		frame.vertices.clear();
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
		m->current = &frame;
		m->acquire_pending = true;
		m->target_ready = false;
		m->bound_pipeline = 0;
		m->bound_vertex = 0;
		m->bound_texture = 0;
		m->params.extent = {float(m->extent.width), float(m->extent.height)};
		m->begin_commands(frame.command);
		return {int(m->extent.width), int(m->extent.height)};
	}

	void vulkan_device::clear_frame(float red, float green, float blue)
	{
		m->clear({{}, m->extent}, red, green, blue);
	}

	void vulkan_device::clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue)
	{
		const int w = int(m->extent.width), h = int(m->extent.height);
		const int left = std::clamp(x, 0, w), right = std::clamp(x + width, 0, w);
		const int top = std::clamp(h - y - height, 0, h), bottom = std::clamp(h - y, 0, h);
		if(right > left && bottom > top)
			m->clear({{left, top}, {std::uint32_t(right - left), std::uint32_t(bottom - top)}}, red, green, blue);
	}

	SDL_Surface* vulkan_device::read_rgba8(drawable_extent size) const
	{
		auto staging = m->make_buffer(VkDeviceSize(size.width) * size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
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
			copy.imageExtent = {m->extent.width, m->extent.height, 1};
			m->vk.CmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.handle, 1, &copy);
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
				const bool bgra = m->target_format == VK_FORMAT_B8G8R8A8_UNORM;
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
			throw;
		}
		m->release(staging);
		return pixels;
	}

	void vulkan_device::present() const
	{
		m->end_pass();
		const auto command = m->current->command;
		const auto& image = m->images[m->image_index];
		if(m->intermediate)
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
		if(shader >= shader_id::level)
			throw render_device_error("Vulkan prototype only supports 2D shaders");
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
		m->vk.DeviceWaitIdle(m->device);
		std::erase_if(m->pipelines, [&](const auto& entry) {
			const auto& pipeline = entry.second;
			if(pipeline.desc.layout != layout) return false;
			if(pipeline.handle) m->vk.DestroyPipeline(m->device, pipeline.handle, nullptr);
			return true;
		});
	}

	pipeline_handle vulkan_device::create_pipeline(const pipeline_desc& desc)
	{
		prepare_shader(desc.shader);
		const auto& raster = desc.raster;
		if(raster.depth != depth_compare::disabled || raster.depth_write || raster.cull != pipeline_cull::none ||
			raster.alpha_to_coverage || raster.depth_slope_bias || raster.depth_constant_bias ||
			raster.blend >= pipeline_blend::lightning)
			throw render_device_error("unsupported Vulkan 2D pipeline state");
		const auto id = m->next_handle++;
		auto& pipeline = m->pipelines.emplace(id, state::pipeline{desc}).first->second;
		if(m->render_pass) pipeline.handle = m->make_pipeline(desc);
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
		// The graphics queue orders earlier uses before this frame's fence.
		if(m->current)
			m->current->retired.push_back(found->second);
		else
		{
			m->vk.DeviceWaitIdle(m->device);
			m->release(found->second);
		}
		m->textures.erase(found);
	}

	void vulkan_device::bind_texture(texture_handle texture) const { m->bound_texture = texture.m_name; }
	void vulkan_device::bind_vertex_buffer(vertex_buffer_handle buffer) const { m->bound_vertex = buffer.m_name; }

	void vulkan_device::set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const
	{
		if(usage != buffer_usage::stream_draw)
			throw render_device_error("Vulkan prototype only supports streamed vertices");
		if(!bytes.empty()) m->current->vertices[m->bound_vertex] = m->stream(bytes);
	}

	void vulkan_device::draw(int first_vertex, int count) const
	{
		if(!m->bound_texture || count <= 0) return;
		m->begin_pass();
		const auto command = m->current->command;
		const auto& pipeline = m->pipelines.at(m->bound_pipeline);
		m->vk.CmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle);
		const auto descriptor = m->textures.at(m->bound_texture).descriptor;
		m->vk.CmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pipeline_layout, 0, 1, &descriptor, 0, nullptr);
		m->vk.CmdPushConstants(command, m->pipeline_layout, draw_stages, 0, sizeof(draw_parameters), &m->params);
		const auto vertex_buffer = m->layouts.at(pipeline.desc.layout.m_name).buffer;
		if(vertex_buffer)
		{
			const auto slice = m->current->vertices.at(vertex_buffer);
			m->vk.CmdBindVertexBuffers(command, 0, 1, &slice.handle, &slice.offset);
		}
		m->vk.CmdDraw(command, std::uint32_t(count), 1, std::uint32_t(first_vertex), 0);
	}
}
#endif
