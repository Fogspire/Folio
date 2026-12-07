#include "FlashCheck.h"

#include <algorithm>
#include <cmath>

namespace uipreview {

namespace {

/** Relative luminance's opposing change, and the darker side's ceiling, from WCAG's general flash. */
constexpr float kGeneralChange = 0.1f;
constexpr float kGeneralDarker = 0.8f;

/** WCAG 2.2's red flash: (R - G - B) x 320 changing by more than 20, at a saturated red. */
constexpr float kRedScale = 320.0f;
constexpr float kRedChange = 20.0f;
constexpr float kRedSaturation = 0.8f;

/** The share of a ten-degree field that may flash together, and that field at 1024x768. */
constexpr double kAreaShare = 0.25;
constexpr double kFieldWidth = 341.0;
constexpr double kFieldHeight = 256.0;

/** Pixels that cross within this long of one another are one flash rather than a ripple. */
constexpr double kCoincidenceSeconds = 0.05;

float Linear(unsigned char value)
{
	const float v = value / 255.0f;
	return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

struct Sample {
	float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
};

bool IsSaturatedRed(const Sample& s)
{
	const float sum = s.r + s.g + s.b;
	return sum > 0.0f && s.r / sum >= kRedSaturation;
}

void BuildSummedArea(const std::vector<int>& mask, int width, int height, std::vector<int>& out)
{
	out.assign((size_t)(width + 1) * (size_t)(height + 1), 0);
	for (int y = 0; y < height; ++y)
	{
		int row = 0;
		for (int x = 0; x < width; ++x)
		{
			row += mask[(size_t)y * width + x];
			out[(size_t)(y + 1) * (width + 1) + (x + 1)] = out[(size_t)y * (width + 1) + (x + 1)] + row;
		}
	}
}

int SumRect(const std::vector<int>& sat, int stride, int x, int y, int w, int h)
{
	const auto at = [&](int ax, int ay) { return sat[(size_t)ay * stride + ax]; };
	return at(x + w, y + h) - at(x, y + h) - at(x + w, y) + at(x, y);
}

std::vector<int> Positions(int extent, int window)
{
	std::vector<int> positions;
	const int stride = std::max(1, window / 4);
	for (int p = 0; p + window <= extent; p += stride)
		positions.push_back(p);
	if (positions.empty() || positions.back() + window < extent)
		positions.push_back(std::max(0, extent - window));
	return positions;
}

} // namespace

FlashAnalyser::FlashAnalyser(int in_width, int in_height, double frame_seconds)
	: width(std::max(1, in_width)), height(std::max(1, in_height))
{
	// Every pixel of a 1080p capture over 90 frames is slow for no gain: a flash big enough to matter
	// covers thousands of them.
	step = std::max(1, std::min(width, height) / 540);
	grid_width = (width + step - 1) / step;
	grid_height = (height + step - 1) / step;

	region_width = std::clamp((int)std::lround(kFieldWidth * width / 1024.0), 1, width);
	region_height = std::clamp((int)std::lround(kFieldHeight * height / 768.0), 1, height);
	grid_region_width = std::clamp((region_width + step - 1) / step, 1, grid_width);
	grid_region_height = std::clamp((region_height + step - 1) / step, 1, grid_height);

	const double seconds = std::max(0.0001, frame_seconds);
	coincidence_frames = std::max(1, (int)std::lround(kCoincidenceSeconds / seconds));
	second_frames = std::max(1, (int)std::lround(1.0 / seconds));

	region_x = Positions(grid_width, grid_region_width);
	region_y = Positions(grid_height, grid_region_height);

	const size_t samples = (size_t)grid_width * (size_t)grid_height;
	const size_t regions = region_x.size() * region_y.size();
	for (Channel* channel : {&general, &red})
	{
		channel->tracks.assign(samples, Track{});
		channel->regions.assign(regions, RegionState{});
	}
}

void FlashAnalyser::AddFrame(const std::vector<unsigned char>& rgba)
{
	if (rgba.size() < (size_t)width * (size_t)height * 4)
		return;

	for (int gy = 0; gy < grid_height; ++gy)
	{
		for (int gx = 0; gx < grid_width; ++gx)
		{
			const size_t pixel = ((size_t)std::min(gy * step, height - 1) * width + std::min(gx * step, width - 1)) * 4;
			const Sample s{Linear(rgba[pixel]), Linear(rgba[pixel + 1]), Linear(rgba[pixel + 2])};
			const size_t index = (size_t)gy * grid_width + gx;

			// General flash: luminance, with the darker side of the pair under 0.8.
			{
				Track& t = general.tracks[index];
				const float v = 0.2126f * s.r + 0.7152f * s.g + 0.0722f * s.b;
				std::int8_t direction = 0;
				float darker = 1.0f;

				if (!t.seen)
				{
					t.low = t.high = v;
					t.seen = true;
				}
				else
				{
					if (t.state >= 0)
						t.high = std::max(t.high, v);
					if (t.state <= 0)
						t.low = std::min(t.low, v);

					if (t.state <= 0 && v - t.low >= kGeneralChange)
					{
						direction = 1;
						darker = t.low;
						t.state = 1;
						t.high = v;
					}
					else if (t.state >= 0 && t.high - v >= kGeneralChange)
					{
						direction = -1;
						darker = v;
						t.state = -1;
						t.low = v;
					}
				}

				if (direction != 0 && darker < kGeneralDarker)
				{
					t.last_direction = direction;
					t.last_frame = frame;
				}
			}

			// Red flash: the red end of the pair has to be a saturated red.
			{
				Track& t = red.tracks[index];
				const float v = std::max(0.0f, s.r - s.g - s.b) * kRedScale;
				const bool saturated = IsSaturatedRed(s);
				std::int8_t direction = 0;
				bool qualifies = false;

				if (!t.seen)
				{
					t.low = t.high = v;
					t.high_saturated = saturated;
					t.seen = true;
				}
				else
				{
					if (t.state >= 0 && v >= t.high)
					{
						t.high = v;
						t.high_saturated = saturated;
					}
					if (t.state <= 0)
						t.low = std::min(t.low, v);

					if (t.state <= 0 && v - t.low > kRedChange)
					{
						direction = 1;
						qualifies = saturated;
						t.state = 1;
						t.high = v;
						t.high_saturated = saturated;
					}
					else if (t.state >= 0 && t.high - v > kRedChange)
					{
						direction = -1;
						qualifies = t.high_saturated;
						t.state = -1;
						t.low = v;
					}
				}

				if (direction != 0 && qualifies)
				{
					t.last_direction = direction;
					t.last_frame = frame;
				}
			}
		}
	}

	std::vector<int> up;
	std::vector<int> down;
	for (Channel* channel : {&general, &red})
	{
		Accumulate(*channel, up, down);
		CountRegions(*channel, up, down);
	}

	++frame;
}

void FlashAnalyser::Accumulate(Channel& channel, std::vector<int>& up, std::vector<int>& down)
{
	std::vector<int> up_mask(channel.tracks.size(), 0);
	std::vector<int> down_mask(channel.tracks.size(), 0);

	for (size_t i = 0; i < channel.tracks.size(); ++i)
	{
		const Track& t = channel.tracks[i];
		if (frame - t.last_frame >= coincidence_frames)
			continue;
		(t.last_direction > 0 ? up_mask : down_mask)[i] = 1;
	}

	BuildSummedArea(up_mask, grid_width, grid_height, up);
	BuildSummedArea(down_mask, grid_width, grid_height, down);
}

void FlashAnalyser::CountRegions(Channel& channel, const std::vector<int>& up, const std::vector<int>& down)
{
	const int threshold = (int)std::ceil(kAreaShare * grid_region_width * grid_region_height);
	const int stride = grid_width + 1;

	size_t index = 0;
	for (const int ry : region_y)
	{
		for (const int rx : region_x)
		{
			RegionState& region = channel.regions[index++];

			const bool rising = SumRect(up, stride, rx, ry, grid_region_width, grid_region_height) >= threshold;
			const bool falling = SumRect(down, stride, rx, ry, grid_region_width, grid_region_height) >= threshold;

			// Only a change of direction is a transition: the same quarter of the region still settling
			// over the next frame or two is the same edge of the same flash.
			std::int8_t direction = 0;
			if (rising && falling)
				direction = region.last_direction > 0 ? -1 : 1;
			else if (rising && region.last_direction <= 0)
				direction = 1;
			else if (falling && region.last_direction >= 0)
				direction = -1;

			if (direction == 0)
				continue;

			region.last_direction = direction;
			region.transitions.push_back(frame);

			const auto first = std::lower_bound(region.transitions.begin(), region.transitions.end(),
				frame - second_frames + 1);
			const int flashes = (int)std::distance(first, region.transitions.end()) / 2;

			if (flashes > channel.worst.flashes)
			{
				channel.worst.flashes = flashes;
				channel.worst.x = rx * step;
				channel.worst.y = ry * step;
				channel.worst.width = std::min(region_width, width - channel.worst.x);
				channel.worst.height = std::min(region_height, height - channel.worst.y);
				channel.worst.first_frame = *first;
				channel.worst.last_frame = frame;
			}
		}
	}
}

} // namespace uipreview
