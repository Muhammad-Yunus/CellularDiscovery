import React, { useState } from 'react';
import { getOperatorColor, getOperatorLogo } from '../utils/geo';

interface OperatorLogoProps {
  name: string;
  mccMnc?: string;
  logoUrl?: string;
  color?: string;
  size?: 'xs' | 'sm' | 'md';
}

/**
 * Renders the crisp official Indonesian operator logo inside an uncluttered container,
 * falling back cleanly to a subtle brand color dot if an image fails to load.
 */
export const OperatorLogo: React.FC<OperatorLogoProps> = ({
  name,
  mccMnc,
  logoUrl,
  color,
  size = 'sm',
}) => {
  const [failed, setFailed] = useState(false);
  const src = logoUrl || getOperatorLogo(name, mccMnc);
  const dotColor = color || getOperatorColor(name, mccMnc);

  const dims =
    size === 'xs'
      ? 'h-4 w-4 rounded-[5px] p-[1px]'
      : size === 'md'
      ? 'h-8 w-8 rounded-lg p-1'
      : 'h-6 w-6 rounded-md p-0.5';

  if (!src || failed) {
    return (
      <span
        className={`inline-block shrink-0 rounded-full ${
          size === 'xs' ? 'h-2 w-2' : size === 'md' ? 'h-3.5 w-3.5' : 'h-2.5 w-2.5'
        }`}
        style={{ backgroundColor: dotColor }}
        aria-hidden="true"
      />
    );
  }

  return (
    <span
      className={`inline-flex shrink-0 items-center justify-center overflow-hidden bg-white ring-1 ring-[#E2E8F0]/80 ${dims}`}
    >
      <img
        src={src}
        alt={`${name} logo`}
        referrerPolicy="no-referrer"
        onError={() => setFailed(true)}
        className="h-full w-full object-contain"
      />
    </span>
  );
};
