#pragma once

#include <cstdint>
#include <vector>

namespace uipreview {

/**
 * WCAG 2.x general flash and red flash thresholds, measured by area.
 *
 * Each sampled pixel is tracked on its own, so a strobe over part of the screen is not diluted by
 * the still remainder. A region flashes when at least a quarter of it changes together, and the
 * region is the 341x256 of a 1024x768 screen that WCAG takes as ten degrees of visual field, scaled
 * to the capture. More than three flashes of either kind in any one second, in any one region, fails.
 */
class FlashAnalyser {
public:
	struct Finding {
		/** The most flashes counted in any one second, in any one region. */
		int flashes = 0;

		/** The region where that happened, in capture pixels from the top left. */
		int x = 0;
		int y = 0;
		int width = 0;
		int height = 0;

		/** The frames of the first and last transition in that second. */
		int first_frame = 0;
		int last_frame = 0;
	};

	FlashAnalyser(int width, int height, double frame_seconds);

	/** One frame of RGBA, top row first, as CaptureBackBuffer gives it. */
	void AddFrame(const std::vector<unsigned char>& rgba);

	const Finding& General() const { return general.worst; }
	const Finding& Red() const { return red.worst; }

	int RegionWidth() const { return region_width; }
	int RegionHeight() const { return region_height; }

private:
	/** A pixel's swing, with hysteresis so a slow fade counts once rather than not at all. */
	struct Track {
		float low = 0.0f;
		float high = 0.0f;
		std::int8_t state = 0;
		bool high_saturated = false;
		bool seen = false;
		std::int8_t last_direction = 0;
		int last_frame = -1000000;
	};

	struct RegionState {
		std::int8_t last_direction = 0;
		std::vector<int> transitions;
	};

	struct Channel {
		std::vector<Track> tracks;
		std::vector<RegionState> regions;
		Finding worst;
	};

	void Accumulate(Channel& channel, std::vector<int>& up, std::vector<int>& down);
	void CountRegions(Channel& channel, const std::vector<int>& up, const std::vector<int>& down);

	int width = 0;
	int height = 0;
	int step = 1;
	int grid_width = 0;
	int grid_height = 0;
	int region_width = 0;
	int region_height = 0;
	int grid_region_width = 0;
	int grid_region_height = 0;
	int coincidence_frames = 1;
	int second_frames = 1;
	int frame = 0;

	std::vector<int> region_x;
	std::vector<int> region_y;

	Channel general;
	Channel red;
};

} // namespace uipreview
