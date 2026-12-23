#pragma once

// https://ptspts.blogspot.com/2013/08/non-recursive-fast-compact-stable-sort.html
//
// Stable, non-recursive mergesort algorithm. Sort a[:n], using temporary
// space of size n starting at tmp. (Please note that mergesort Algorithm
// 5.2.4N and Algorithm 5.2.4S from Knuth's TAOCP are not stable. Please 
// note that most implementations of mergesort found online are recursive,
// thus slower.)
//
// by pts@fazekas.hu at Sun Aug 18 19:23:36 CEST 2013
template <typename T, typename TContext>
VOID TMergeSort (T* a, size_t n, T* tmp, bool (*is_less)(const T&, const T&, TContext*), TContext* pContext)
{
	for(size_t f = 1; f < n; f += 2)
	{
		// Unfold the first pass for speedup.
		if(is_less(a[f], a[f - 1], pContext))
		{
			T t = a[f];
			a[f] = a[f - 1];
			a[f - 1] = t;
		}
	}

	bool s = false;
	for(size_t p = 2; p != 0 && p < n; p <<= 1, s = !s)
	{
		// Now all sublists of p are already sorted.
		T* z = tmp;
		for(size_t i = 0; i < n; i += p << 1)
		{
			T *x = a + i;
			T *y = x + p;
			size_t xn = p < n - i ? p : n - i;
			size_t yn = (p << 1) < n - i ? p : p < n - i ? n - p - i : 0;

			if(xn > 0 && yn > 0 && is_less(*y, x[xn - 1], pContext))
			{
				// Optimization (S), Java 1.6 also has it.
				for(;;)
				{
					if(is_less(*y, *x, pContext))
					{
						*z++ = *y++;
						if(--yn == 0) break;
					}
					else
					{
						*z++ = *x++;
						if(--xn == 0) break;
					}
				}
			}

			while(xn > 0)
			{
				// Copy from *x first because of (S).
				*z++ = *x++;
				--xn;
			}
			while(yn > 0)
			{
				*z++ = *y++;
				--yn;
			}
		}
		z = a; a = tmp; tmp = z;
	}

	if(s)
	{
		// Copy from tmp to result.
		for(T *x = tmp, *y = a, * const x_end = tmp + n; x != x_end; ++x, ++y)
		{
			*x = *y;
		}
	}
}
