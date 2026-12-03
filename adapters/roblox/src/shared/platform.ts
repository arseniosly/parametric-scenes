// Browser APIs the shared generator uses, implemented for Luau.

export const JSMath = {
	PI: math.pi,
	abs: math.abs,
	floor: math.floor,
	ceil: math.ceil,
	round: (x: number) => math.floor(x + 0.5),
	min: math.min,
	max: math.max,
	sin: math.sin,
	cos: math.cos,
	tan: math.tan,
	atan: math.atan,
	atan2: math.atan2,
	asin: math.asin,
	acos: math.acos,
	sqrt: math.sqrt,
	exp: math.exp,
	log: math.log,
	sign: math.sign,
	pow: (a: number, b: number) => a ** b,
	hypot: (...v: number[]) => {
		let s = 0;
		for (const x of v) s += x * x;
		return math.sqrt(s);
	},
};

/** Byte code of character i (0-based), like String.prototype.charCodeAt. */
export function charCode(s: string, i: number): number {
	return string.byte(s, i + 1)[0];
}

/** "#rrggbb" → integer. */
export function parseHex(h: string): number {
	return tonumber(string.sub(h, 2), 16) as number;
}
