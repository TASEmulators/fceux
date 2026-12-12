#pragma once

#include <algorithm>
#include <cmath>

class TimingSampleAverage
{
public:
	void add(double value, unsigned int batchSize)
	{
		++count;
		const double delta = value - mean;
		mean += delta / count;
		m2 += delta * (value - mean);
		if (count == batchSize)
		{
			lastAverage = mean;
			lastDeviation = std::sqrt(std::max(0.0, m2 / count));
			valid = true;
			mean = 0.0;
			m2 = 0.0;
			count = 0;
		}
	}

	bool result(double &value, double &deviation) const
	{
		if (!valid)
			return false;
		value = lastAverage;
		deviation = lastDeviation;
		return true;
	}

	void clear()
	{
		mean = 0.0;
		m2 = 0.0;
		count = 0;
		lastAverage = 0.0;
		lastDeviation = 0.0;
		valid = false;
	}

private:
	double mean = 0.0;
	double m2 = 0.0;
	double lastAverage = 0.0;
	double lastDeviation = 0.0;
	unsigned int count = 0;
	bool valid = false;
};
